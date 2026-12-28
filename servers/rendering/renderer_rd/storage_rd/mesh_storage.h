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

#include "core/goddem/gdr/gdr.h"
#include "core/templates/local_vector.h"
#include "core/templates/rid_owner.h"
#include "core/templates/self_list.h"
#include "servers/rendering/parallel_execution.h"
#include "servers/rendering/parallel_mesh_aabb.h"
#include "servers/rendering/renderer_compositor.h"
#include "servers/rendering/renderer_rd/shaders/gdr_animation.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/gdr_attachment_pose.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/skeleton.glsl.gen.h"
#include "servers/rendering/rendering_server_globals.h"
#include "servers/rendering/storage/mesh_storage.h"
#include "servers/rendering/storage/utilities.h"

namespace RendererRD {

class MeshStorage : public RendererMeshStorage {
public:
	enum DefaultRDBuffer {
		DEFAULT_RD_BUFFER_VERTEX,
		DEFAULT_RD_BUFFER_NORMAL,
		DEFAULT_RD_BUFFER_TANGENT,
		DEFAULT_RD_BUFFER_COLOR,
		DEFAULT_RD_BUFFER_TEX_UV,
		DEFAULT_RD_BUFFER_TEX_UV2,
		DEFAULT_RD_BUFFER_CUSTOM0,
		DEFAULT_RD_BUFFER_CUSTOM1,
		DEFAULT_RD_BUFFER_CUSTOM2,
		DEFAULT_RD_BUFFER_CUSTOM3,
		DEFAULT_RD_BUFFER_BONES,
		DEFAULT_RD_BUFFER_WEIGHTS,
		DEFAULT_RD_BUFFER_MAX,
	};

	enum IndirectMultiMesh : uint32_t {
		INDIRECT_MULTIMESH_COMMAND_STRIDE = 5
	};

private:
	static MeshStorage *singleton;

	RID default_rd_storage_buffer;

	/* Mesh */

	RID mesh_default_rd_buffers[DEFAULT_RD_BUFFER_MAX];

	struct MeshInstance;

	struct Mesh {
		struct Surface {
			RSE::PrimitiveType primitive = RSE::PRIMITIVE_POINTS;
			uint64_t format = 0;

			uint32_t vertex_count = 0;
			RID vertex_buffer;
			uint32_t vertex_buffer_size = 0;
			// M4 batched pool slice size: per-vertex interleaved stride (position + normal(+tangent))
			// times vertex_count, without the trailing 4-byte padding added to the source vertex
			// buffer for the uncompressed normal-only layout. The pool and base-vertex math use
			// this exact slice size so slot*vertex_count base vertices land on slice boundaries.
			uint32_t batch_slice_bytes = 0;
			// M4 batched draw attributes: attribute data (color/uv/custom) is static per mesh but
			// base-vertex indexed draws advance every attribute buffer by base_vertex, so the
			// attribute buffer is replicated per pool slot when its size is bounded by the vertex
			// slice size. Larger attribute buffers keep the per-instance offset path.
			Vector<uint8_t> attribute_data;
			bool batch_shared_vao_eligible = false;
			RID batch_attribute_buffer;
			uint32_t batch_attribute_capacity = 0;

			RID attribute_buffer;
			uint32_t attribute_buffer_size = 0;

			RID skin_buffer;
			uint32_t skin_buffer_size = 0;

			// A different pipeline needs to be allocated
			// depending on the inputs available in the
			// material.
			// There are never that many geometry/material
			// combinations, so a simple array is the most
			// cache-efficient structure.

			struct Version {
				uint64_t input_mask = 0;
				uint32_t current_buffer = 0;
				uint32_t previous_buffer = 0;
				bool input_motion_vectors = false;
				bool point_size_emulated = false;
				RD::VertexFormatID vertex_format = 0;
				RID vertex_array;
			};

			SpinLock version_lock; //needed to access versions
			Version *versions = nullptr; //allocated on demand
			uint32_t version_count = 0;

			// M4 batched pool draw versions: interleaved pool layout shared by every
			// batched instance of this surface (one VAO per input mask; per-instance
			// slice selected by the draw's base vertex, no per-instance buffer offset).
			struct BatchVersion {
				uint64_t input_mask = 0;
				bool input_motion_vectors = false;
				bool point_size_emulated = false;
				RD::VertexFormatID vertex_format = 0;
				RID vertex_array;
			};
			BatchVersion *batch_versions = nullptr;
			uint32_t batch_version_count = 0;
			// Unique per-surface generation, bumped whenever batch versions are
			// released, for thread-local lookup caches.
			uint64_t cache_generation = 0;

			RID index_buffer;
			uint32_t index_buffer_size = 0;
			RID index_array;
			uint32_t index_count = 0;
			/// Combined index buffer holding the base LOD followed by every generated LOD.
			RID combined_index_buffer;
			RID combined_index_array;
			uint32_t combined_index_count = 0;

			struct LOD {
				float edge_length = 0.0;
				uint32_t index_count = 0;
				RID index_buffer;
				uint32_t index_buffer_size = 0;
				RID index_array;
			};

			LOD *lods = nullptr;
			uint32_t lod_count = 0;

			AABB aabb;

			Vector<AABB> bone_aabbs;

			// Transform used in runtime bone AABBs compute.
			// As bone AABBs are saved in Mesh space, but bones animation is in Skeleton space.
			Transform3D mesh_to_skeleton_xform;

			// Precomputed at surface creation (Plan A Phase 1.5): bone_aabbs
			// already transformed into skeleton space, and the inverse of
			// mesh_to_skeleton_xform. mesh_get_aabb() otherwise redoes both
			// transforms per bone per call — 8,250 calls/frame at 1,000
			// animated avatars, measured ~10 ms/frame on WebGPU.
			Vector<AABB> bone_aabbs_skeleton_space;
			// Compact active-bone lists (sentinel/unused bones removed) used by mesh_get_aabb().
			Vector<int> active_bone_indices;
			Vector<AABB> active_bone_aabbs_skeleton_space;
			Transform3D skeleton_to_mesh_xform;

			Vector4 uv_scale;

			RID blend_shape_buffer;
			uint32_t blend_shape_buffer_size = 0;

			RID material;

			uint32_t render_index = 0;
			uint64_t render_pass = 0;

			uint32_t multimesh_render_index = 0;
			uint64_t multimesh_render_pass = 0;

			uint32_t particles_render_index = 0;
			uint64_t particles_render_pass = 0;

			RID uniform_set;

			// Cached skinning batch slot for the current update pass.
			uint64_t skinning_batch_pass = UINT64_MAX;
			int skinning_batch_index = -1;

			// M4 batched compute skinning pool (WebGPU skeleton-atlas fast path).
			// batch_pool_buffer holds batch_pool_capacity slices of vertex_buffer_size bytes.
			RID batch_pool_buffer;
			uint32_t batch_pool_capacity = 0;
			uint32_t batch_next_slot = 0;
			bool batch_pool_grow_pending = false;
			LocalVector<uint32_t> batch_free_slots;
			RID batch_task_buffer;
			uint32_t batch_task_capacity = 0; // task slots (each 2 uints)
			RID batch_params_buffer;
			RID batch_uniform_set;
			uint64_t batch_frame_stamp = 0;
			uint32_t batch_last_task_count = UINT32_MAX;
			// True when the batched pool, task buffer, params buffer and
			// batched-skinning uniform set are all valid. Maintained by
			// _skinning_pool_rebuild_uniform_set() / _skinning_pool_free_buffers()
			// so the per-instance skinning loop avoids repeated RID validity checks.
			bool batch_ready = false;
			// One M4 batched skinning task: destination pool slice offset in
			// uint32 units followed by the skeleton atlas vec4 offset. The
			// memory layout matches the two uint32s read by skeleton.glsl.
			struct BatchTask {
				uint32_t dst_offset = 0;
				uint32_t bone_offset = 0;
			};
			static_assert(sizeof(BatchTask) == 2 * sizeof(uint32_t), "BatchTask must match the two uint32s read by skeleton.glsl.");
			LocalVector<BatchTask> batch_task_data; // active tasks in dispatch order
		};

		uint32_t blend_shape_count = 0;
		RSE::BlendShapeMode blend_shape_mode = RSE::BLEND_SHAPE_MODE_NORMALIZED;

		Surface **surfaces = nullptr;
		uint32_t surface_count = 0;

		bool has_bone_weights = false;

		AABB aabb;
		AABB custom_aabb;
		uint64_t skeleton_aabb_version = 0;
		RID skeleton_aabb_rid;
		uint64_t gpu_aabb_version = 1; ///< Bumped when surfaces change so GPU AABB profiles rebuild.
		// Per-batch surface-view cache stamp for mesh_get_aabb_batch() (M1).
		uint64_t aabb_batch_stamp = 0;
		uint32_t aabb_batch_surface_offset = 0;

		Vector<RID> material_cache;

		List<MeshInstance *> instances;

		RID shadow_mesh;
		HashSet<Mesh *> shadow_owners;

		String path;

		Dependency dependency;
	};

	mutable RID_Owner<Mesh, true> mesh_owner;

	/* Mesh Instance API */

	struct MeshInstance {
		Mesh *mesh = nullptr;
		RID skeleton;
		struct Surface {
			RID vertex_buffer[2];
			RID uniform_set[2];
			RID params_buffer;
			uint32_t params_bone_offset = UINT32_MAX;
			bool params_buffer_initialized = false;
			uint32_t current_buffer = 0;
			uint32_t previous_buffer = 0;
			uint64_t last_change = 0;

			Mesh::Surface::Version *versions = nullptr; //allocated on demand
			uint32_t version_count = 0;
			uint32_t batch_slot = UINT32_MAX; // M4 batched pool slot; UINT32_MAX = legacy per-instance buffers.
		};
		LocalVector<Surface> surfaces;
		LocalVector<float> blend_weights;

		RID blend_weights_buffer;
		List<MeshInstance *>::Element *I = nullptr; //used to erase itself
		uint64_t skeleton_version = 0;
		bool dirty = false;
		bool weights_dirty = false;
		SelfList<MeshInstance> weight_update_list;
		SelfList<MeshInstance> array_update_list;
		Transform2D canvas_item_transform_2d;
		MeshInstance() :
				weight_update_list(this), array_update_list(this) {}
	};

	RD::VertexFormatID _mesh_surface_generate_vertex_format(uint64_t p_surface_format, uint64_t p_input_mask, bool p_instanced_surface, bool p_input_motion_vectors, bool p_point_size_emulated, uint32_t &r_position_stride, bool p_batched_interleaved = false);
	void _mesh_surface_generate_version_for_input_mask(Mesh::Surface::Version &v, Mesh::Surface *s, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, MeshInstance::Surface *mis = nullptr, uint32_t p_current_buffer = 0, uint32_t p_previous_buffer = 0, bool p_batched_interleaved = false);
	void _mesh_surface_get_batch_version(Mesh::Surface *s, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format);
	void _mesh_surface_release_batch_versions(Mesh::Surface *s);
	void _mesh_surface_clear(Mesh *p_mesh, int p_surface);

	void _mesh_instance_clear(MeshInstance *mi);
	void _mesh_instance_add_surface(MeshInstance *mi, Mesh *mesh, uint32_t p_surface);
	void _mesh_instance_add_surface_buffer(MeshInstance *mi, Mesh *mesh, MeshInstance::Surface *s, uint32_t p_surface, uint32_t p_buffer_index);
	void _mesh_instance_remove_surface(MeshInstance *mi, int p_surface);

	mutable RID_Owner<MeshInstance> mesh_instance_owner;

	SelfList<MeshInstance>::List dirty_mesh_instance_weights;
	SelfList<MeshInstance>::List dirty_mesh_instance_arrays;

	/* MultiMesh */

	struct MultiMesh {
		RID mesh;
		int instances = 0;
		RSE::MultimeshTransformFormat xform_format = RSE::MULTIMESH_TRANSFORM_3D;
		bool uses_colors = false;
		bool uses_custom_data = false;
		int visible_instances = -1;
		AABB aabb;
		AABB custom_aabb;
		bool aabb_dirty = false;
		bool buffer_set = false;
		bool indirect = false;
		bool motion_vectors_enabled = false;
		uint32_t motion_vectors_current_offset = 0;
		uint32_t motion_vectors_previous_offset = 0;
		uint64_t motion_vectors_last_change = -1;
		uint32_t stride_cache = 0;
		uint32_t color_offset_cache = 0;
		uint32_t custom_data_offset_cache = 0;

		Vector<float> data_cache; //used if individual setting is used
		bool *data_cache_dirty_regions = nullptr;
		uint32_t data_cache_dirty_region_count = 0;
		bool *previous_data_cache_dirty_regions = nullptr;
		uint32_t previous_data_cache_dirty_region_count = 0;

		RID buffer; //storage buffer
		RID uniform_set_3d;
		RID uniform_set_2d;
		RID command_buffer; //used if indirect setting is used

		bool dirty = false;
		MultiMesh *dirty_list = nullptr;

		RendererMeshStorage::MultiMeshInterpolator interpolator;

		Dependency dependency;
	};

	mutable RID_Owner<MultiMesh, true> multimesh_owner;

	MultiMesh *multimesh_dirty_list = nullptr;

	_FORCE_INLINE_ void _multimesh_make_local(MultiMesh *multimesh) const;
	_FORCE_INLINE_ void _multimesh_enable_motion_vectors(MultiMesh *multimesh);
	_FORCE_INLINE_ void _multimesh_update_motion_vectors_data_cache(MultiMesh *multimesh);
	_FORCE_INLINE_ bool _multimesh_uses_motion_vectors(MultiMesh *multimesh);
	_FORCE_INLINE_ void _multimesh_mark_dirty(MultiMesh *multimesh, int p_index, bool p_aabb);
	_FORCE_INLINE_ void _multimesh_mark_all_dirty(MultiMesh *multimesh, bool p_data, bool p_aabb);
	_FORCE_INLINE_ void _multimesh_re_create_aabb(MultiMesh *multimesh, const float *p_data, int p_instances);
	_FORCE_INLINE_ void _multimesh_create_indirect_command_buffer(MultiMesh *multimesh);

	/* Skeleton */

	struct SkeletonShader {
		struct PushConstant {
			uint32_t has_normal;
			uint32_t has_tangent;
			uint32_t has_skeleton;
			uint32_t has_blend_shape;

			uint32_t vertex_count;
			uint32_t vertex_stride;
			uint32_t skin_stride;
			uint32_t skin_weight_offset;

			uint32_t blend_shape_count;
			uint32_t normalized_blend_shapes;
			uint32_t normal_tangent_stride;
			uint32_t bone_offset; // vec4 offset into atlas buffer (replaces pad1)
			float skeleton_transform_x[2];
			float skeleton_transform_y[2];

			float skeleton_transform_offset[2];
			float inverse_transform_x[2];

			float inverse_transform_y[2];
			float inverse_transform_offset[2];
		};

		enum {
			UNIFORM_SET_INSTANCE = 0,
			UNIFORM_SET_SURFACE = 1,
			UNIFORM_SET_SKELETON = 2,
		};
		enum {
			SHADER_MODE_2D,
			SHADER_MODE_3D,
			SHADER_MODE_BATCHED_3D,
			SHADER_MODE_MAX
		};

		SkeletonShaderRD shader;
		RID version;
		RID version_shader[SHADER_MODE_MAX];
		RID pipeline[SHADER_MODE_MAX];

		RID default_skeleton_uniform_set;
	} skeleton_shader;

	/**
	 * GPU animation clip descriptor stored in MeshStorage.
	 *
	 * Purpose: Owns the per-clip track headers and key data uploaded to the
	 * animation compute shader. Shared by all AnimationMixers using the same
	 * Animation resource.
	 * Parameters: N/A (plain registry record).
	 * Returns: N/A.
	 * Side effects: Rebuilt by gdr_animation_clip_update().
	 * Thread safety: Render-thread only.
	 * Performance: Small static record; headers/keys are compact arrays.
	 * Limitations: Linear transform tracks only (validated by the clip builder).
	 */
	struct GdrAnimClip {
		LocalVector<int> headers; ///< Packed [kind, key_offset, key_count, pad] per track.
		LocalVector<float> keys; ///< Packed [time, x, y, z, w] keys.
		uint32_t header_offset = 0; ///< Global uint offset of this clip's headers.
		uint32_t key_offset = 0; ///< Global float offset of this clip's keys.
		uint32_t track_count = 0; ///< Number of tracks in the clip.
		uint32_t info_index = 0; ///< Stable slot in gdr_anim_clip_infos.
	};
	LocalVector<uint32_t> gdr_anim_clip_free_indices;

	/**
	 * GPU animation instance record stored in MeshStorage.
	 *
	 * Purpose: Maps a renderer skeleton animation instance RID to its setup
	 * arrays and shader InstanceInfo slot.
	 * Parameters: N/A (plain registry record).
	 * Returns: N/A.
	 * Side effects: Updated by gdr_animation_instance_setup().
	 * Thread safety: Render-thread only.
	 * Performance: Fixed small record.
	 * Limitations: Requires a single identity skin binding.
	 */
	struct GdrAnimInstance {
		uint32_t info_index = 0; ///< Index into gdr_anim_instance_infos.
		uint32_t atlas_offset = 0; ///< Cached skeleton atlas vec4 offset.
		uint64_t attachment_bone_mask = 0; ///< BoneAttachment bones updated per frame from VAT.
		RID skeleton; ///< Bound renderer skeleton RID.
		bool valid = false; ///< True when setup completed successfully.
	};

	/** Mirrors InstanceInfo in gdr_animation.glsl/gdr_attachment_pose.glsl. */
	struct GdrAnimInstanceInfo {
		uint32_t parent_offset;
		uint32_t track_offset;
		uint32_t pose_offset;
		uint32_t clip_index;
		uint32_t bone_count;
		uint32_t atlas_offset;
		uint32_t bind_pose_offset;
		uint32_t vat_clip_index; // UINT32_MAX for legacy track clip, else VAT clip slot.
		uint32_t attachment_mask_lo; // Attachment bones 0..31 refreshed each frame from VAT.
		uint32_t attachment_mask_hi; // Attachment bones 32..63 refreshed each frame from VAT.
	};

	/** External baked VAT animation asset registered with the renderer. */
	struct GdrVatAsset {
		uint32_t clip_base = 0;
		uint32_t clip_count = 0;
		bool valid = false;
	};

	/** Mirrors VatClipInfo in gdr_animation.glsl (32 bytes). */
	struct GdrVatClipInfo {
		uint32_t texel_offset;
		uint32_t width;
		uint32_t height;
		uint32_t row_offset;
		uint32_t frame_count;
		float sample_rate;
		uint32_t looping;
		uint32_t pad;
	};

	/** Mirrors ClipInfo in gdr_animation.glsl (16 bytes). */
	struct GdrAnimClipInfo {
		uint32_t header_offset;
		uint32_t key_offset;
		uint32_t track_count;
		uint32_t pad;
	};

	/** Mirrors BatchItem in gdr_animation.glsl (16 bytes). */
	struct GdrAnimBatchItem {
		uint32_t instance_index;
		uint32_t output_offset;
		float time;
		uint32_t pad;
	};

	/** GPU animation compute pipeline and persistent buffers. */
	GdrAnimationShaderRD gdr_animation_shader;
	RID gdr_animation_shader_version;
	RID gdr_animation_pipeline;
	RID gdr_animation_uniform_set;
	RID gdr_animation_uniform_atlas;
	RID gdr_animation_uniform_global;
	RID gdr_anim_instance_info_buffer;
	RID gdr_anim_setup_int_buffer;
	RID gdr_anim_setup_float_buffer;
	RID gdr_anim_clip_info_buffer;
	RID gdr_anim_clip_header_buffer;
	RID gdr_anim_clip_key_buffer;
	RID gdr_anim_batch_item_buffer;
	uint32_t gdr_anim_instance_info_capacity = 0;
	uint32_t gdr_anim_setup_int_capacity = 0;
	uint32_t gdr_anim_setup_float_capacity = 0;
	uint32_t gdr_anim_clip_info_capacity = 0;
	uint32_t gdr_anim_clip_header_capacity = 0;
	uint32_t gdr_anim_clip_key_capacity = 0;
	uint32_t gdr_anim_batch_item_capacity = 0;
	// Skeleton atlas layout generation used for the last per-instance atlas
	// offset validation in gdr_animation_evaluate_batch(). When unchanged,
	// every setup instance already holds its current atlas offset and the
	// per-frame skeleton lookup/validation loop can be skipped.
	uint64_t gdr_anim_last_atlas_layout_generation = 0;
	LocalVector<GdrAnimInstanceInfo> gdr_anim_instance_infos;
	LocalVector<uint32_t> gdr_anim_setup_ints;
	LocalVector<float> gdr_anim_setup_floats;
	LocalVector<GdrAnimClipInfo> gdr_anim_clip_infos;
	LocalVector<uint32_t> gdr_anim_clip_headers;
	LocalVector<float> gdr_anim_clip_keys;
	LocalVector<GdrAnimBatchItem> gdr_anim_batch_items;
	bool gdr_anim_instance_buffers_dirty = false;
	bool gdr_anim_clip_buffers_dirty = false;
	RID_Owner<GdrAnimClip, true> gdr_anim_clip_owner;
	RID_Owner<GdrAnimInstance, true> gdr_anim_instance_owner;
	uint32_t gdr_anim_last_batch_count = 0;

	// Bone VAT asset storage shared by VAT-enabled GPU animation instances.
	RID_Owner<GdrVatAsset, true> gdr_vat_asset_owner;
	LocalVector<GdrVatClipInfo> gdr_vat_clip_infos;
	LocalVector<float> gdr_vat_texels;
	RID gdr_vat_clip_info_buffer;
	RID gdr_vat_texel_buffer;
	uint32_t gdr_vat_clip_info_capacity = 0;
	uint32_t gdr_vat_texel_capacity = 0;
	bool gdr_vat_buffers_dirty = false;
	RID gdr_animation_uniform_vat_clips;
	RID gdr_animation_uniform_vat_texels;

	/** Per-frame VAT attachment bone pose update pipeline and buffers. */
	GdrAttachmentPoseShaderRD gdr_attachment_pose_shader;
	RID gdr_attachment_pose_shader_version;
	RID gdr_attachment_pose_pipeline;
	RID gdr_attachment_pose_uniform_set;
	RID gdr_attachment_pose_uniform_instances;
	RID gdr_attachment_pose_uniform_setup_ints;
	RID gdr_attachment_pose_uniform_setup_floats;
	RID gdr_attachment_pose_uniform_vat_clips;
	RID gdr_attachment_pose_uniform_vat_texels;
	RID gdr_attachment_pose_uniform_global;
	RID gdr_attachment_pose_uniform_times;
	LocalVector<float> gdr_anim_attachment_times;
	RID gdr_anim_attachment_time_buffer;
	uint32_t gdr_anim_attachment_time_capacity = 0;
	bool gdr_anim_attachment_times_dirty = false;

	/**
	 * Ensures a persistent GPU animation storage buffer is large enough.
	 *
	 * Purpose: Grows one buffer lazily to a power-of-two capacity and updates
	 * the capacity field.
	 * Parameters: r_buffer - buffer RID to create/grow; r_capacity - current
	 * capacity in elements; p_required - required element count; p_stride -
	 * bytes per element.
	 * Returns: Nothing.
	 * Side effects: May free/recreate the storage buffer and invalidate the
	 * animation uniform set when the buffer RID changes.
	 * Thread safety: Render-thread only.
	 * Performance: Early-out when capacity suffices.
	 * Limitations: Callers must mark the corresponding CPU mirror dirty.
	 */
	void _gdr_anim_ensure_buffer(RID &r_buffer, uint32_t &r_capacity, uint32_t p_required, uint32_t p_stride);

	/**
	 * Uploads dirty GPU animation buffers before a compute dispatch.
	 *
	 * Purpose: Pushes instance setup arrays, clip tables and batch items to the
	 * GPU once per frame, rebuilding clip tables when any clip changed.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Calls buffer_update on dirty buffers and clears flags.
	 * Thread safety: Render-thread only.
	 * Performance: Full-buffer upload only on setup/clip changes; batch items
	 * upload per evaluation batch.
	 * Limitations: Requires the CPU mirror vectors to match buffer capacities.
	 */
	void _gdr_anim_upload_buffers();

	/**
	 * Returns the cached GPU animation uniform set.
	 *
	 * Purpose: Builds/reuses the set binding all animation buffers and the
	 * current skeleton atlas buffer.
	 * Parameters: None.
	 * Returns: Valid uniform set RID or invalid when the atlas is unavailable.
	 * Side effects: May recreate the set when the atlas buffer changes.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) cache hit.
	 * Limitations: Requires all animation buffers and the atlas buffer valid.
	 */
	RID _gdr_anim_get_uniform_set();

	/**
	 * Returns the cached VAT attachment-pose uniform set.
	 *
	 * Purpose: Binds the GPU animation setup/VAT buffers, skeleton global-pose
	 * mirror and per-instance current clip times for the lightweight attachment
	 * bone pose pass.
	 * Parameters: None.
	 * Returns: Valid uniform set RID or invalid when required buffers are not
	 * ready.
	 * Side effects: May recreate the set when any bound buffer RID changes.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) cache hit.
	 * Limitations: Requires the shared GPU animation setup/VAT buffers and
	 * skeleton global-pose buffer to be valid.
	 */
	RID _gdr_attachment_pose_get_uniform_set();

	struct SkinningDispatchTask {
		RID instance_uniform_set;
		RID skeleton_uniform_set;
		uint32_t vertex_count = 0;
	};

	struct SkinningDispatchBatch {
		RID surface_uniform_set;
		bool array_is_2d = false;
		LocalVector<SkinningDispatchTask> tasks;
	};

	LocalVector<SkinningDispatchBatch> skinning_batches;
	uint64_t skinning_batch_pass_counter = 0;

	// M4 batched compute skinning scratch (per frame).
	uint64_t skinning_batch_frame_stamp = 0;
	LocalVector<Mesh::Surface *> skinning_batched_surfaces;
	struct PendingPoolGrow {
		Mesh *mesh = nullptr;
		uint32_t surface_index = 0;
		Mesh::Surface *surface = nullptr;
	};
	LocalVector<PendingPoolGrow> pending_pool_grows;

	bool _skinning_pool_surface_eligible(const Mesh *p_mesh, const Mesh::Surface *p_surface) const;
	uint32_t _skinning_pool_alloc_slot(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface);
	void _skinning_pool_ensure_capacity(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface, uint32_t p_required_capacity);
	void _skinning_pool_rebuild_uniform_set(Mesh::Surface *p_surface);
	void _skinning_pool_resize(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface, uint32_t p_new_capacity);
	void _skinning_pool_ensure_task_capacity(Mesh::Surface *p_surface, uint32_t p_task_count);
	// Frees the per-surface batched skinning pool/task/params GPU resources.
	void _skinning_pool_free_buffers(Mesh::Surface *p_surface);
	// Forces mesh instances using this surface back from batched pool slots to
	// legacy per-instance buffers (called before pool resize/teardown).
	void _skinning_pool_invalidate_instances(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface);
	// Releases cached vertex-array versions for one instance surface.
	void _mesh_instance_release_cached_versions(Mesh::Surface *p_mesh_surface, MeshInstance::Surface *p_mi_surface);
	// Converts one mesh instance surface from batched-pool mode to legacy buffers.
	void _mesh_instance_convert_batched_to_legacy(MeshInstance *p_mi, uint32_t p_surface_index);
	// Converts every batched mesh instance surface to legacy buffers (e.g. when
	// the batched skinning pool is disabled or torn down).
	void _skinning_convert_all_batched_to_legacy();
	// Fills the compute push constants used by the batched skinning dispatch.
	void _fill_batch_push_constant(const Mesh::Surface *p_surface, uint32_t p_task_count, SkeletonShader::PushConstant &r_pc) const;

	// Persistent scratch for mesh_get_aabb_batch() (M1). Cleared per batch,
	// capacities retained across frames. Surface views are cached per unique
	// Mesh pointer for the duration of one batch only (Mesh::aabb_batch_stamp),
	// so no hash map or per-frame allocation is needed.
	mutable ParallelMeshAABB::Batch mesh_aabb_batch_scratch;
	uint64_t mesh_aabb_batch_stamp_counter = 0;

	struct Skeleton {
		bool use_2d = false;
		int size = 0;
		LocalVector<float> data;
		RID buffer; // Per-skeleton buffer (used when atlas is disabled)

		bool dirty = false;
		Skeleton *dirty_list = nullptr;
		Transform2D base_transform_2d;

		RID uniform_set_3d;
		RID uniform_set_mi;

		uint32_t atlas_offset = 0; // Offset in vec4s into the atlas buffer
		uint32_t atlas_alloc_size = 0; // Allocated size in floats in the atlas

		bool gpu_animated = false; ///< True when GPU animation owns this skeleton's atlas slot.
		uint64_t version = 1;
		uint32_t animation_lod_publish_frame = 0; ///< Publish frame stamp for renderer LOD tracking.
		uint8_t animation_lod_level = 0; ///< Min selected mesh LOD level seen this publish frame.
		uint32_t animation_lod_touched_index = UINT32_MAX; ///< Index in the publish batch scratch arrays.
		uint32_t animation_lod_slot = UINT32_MAX; ///< Dense GDR animation LOD snapshot slot id (UINT32_MAX until first publish).

		Dependency dependency;
	};

	// Per-frame animation LOD snapshot accumulation (render thread only).
	// Renderer touches each visible skinned skeleton with its min selected mesh
	// LOD level; end_publish sends the batch to GDR::animation_lod_publish_snapshot().
	uint32_t animation_lod_publish_frame = 0;
	LocalVector<uint32_t> animation_lod_touched_slots; ///< Dense GDR snapshot slot ids touched this publish frame.
	LocalVector<uint8_t> animation_lod_touched_levels; ///< Effective mesh LOD levels for touched slots.
	// Consecutive geometry parts usually share one skeleton; cache the last
	// lookup pointer so touch avoids a RID hash lookup per mesh part.
	RID animation_lod_last_touch_rid;
	Skeleton *animation_lod_last_touch_skeleton = nullptr;

	mutable RID_Owner<Skeleton, true> skeleton_owner;
	RID last_bone_skeleton_rid;
	Skeleton *last_bone_skeleton = nullptr;

	_FORCE_INLINE_ void _skeleton_make_dirty(Skeleton *skeleton);

	Skeleton *skeleton_dirty_list = nullptr;

	// Skeleton atlas: single GPU buffer holding all bone data (bulk-upload optimization)
	bool use_skeleton_atlas = false;
	RID skeleton_atlas_buffer;
	/**
	 * Parallel GPU-only global-pose mirror for GPU-owned skeletons.
	 *
	 * Purpose: Stores each bone's skeleton-space global affine (same 12-float
	 * layout and atlas offsets as skeleton_atlas_buffer) so GDR attachment/ prop
	 * transforms can be derived without a GPU-to-CPU readback. Written by
	 * gdr_animation.glsl alongside the skin transform.
	 * Side effects: Resized/copied with skeleton_atlas_buffer; bound by the GPU
	 * animation uniform set and the GDR attachment/AABB compute pass.
	 * Thread safety: Render-thread only.
	 * Limitations: Only valid for skeletons evaluated by gpu_animation; content
	 * is preserved across atlas growth via buffer_copy.
	 */
	RID skeleton_global_buffer;
	RID skeleton_atlas_uniform_set; // For compute skinning shader.
	mutable RID skeleton_atlas_uniform_set_3d; // For scene draw shader (lazily created).
	LocalVector<float> skeleton_atlas_data; // CPU mirror
	uint32_t skeleton_atlas_used = 0; // Floats used (high-water mark of the bump allocator)
	uint32_t skeleton_atlas_capacity = 0; // Floats allocated
	uint64_t skeleton_atlas_layout_generation = 1; ///< Bumped when skeleton atlas offsets change.
	uint64_t skeleton_atlas_buffer_generation = 1; ///< Bumped when the atlas buffer RID is recreated.
	// Reclaimed slots, keyed by slot size in floats -> float offsets into the atlas.
	// Exact-size reuse only, which is what a pool of identical skeletons produces;
	// a slot whose size never recurs stays parked here rather than being coalesced.
	HashMap<uint32_t, LocalVector<uint32_t>> skeleton_atlas_free_slots;
	uint32_t _skeleton_atlas_alloc(uint32_t p_float_count);
	void _skeleton_atlas_release(Skeleton *p_skeleton);
	// Authoritative CPU-side bone data: in atlas mode it lives directly in the
	// atlas mirror at the skeleton's slot; otherwise in the per-skeleton buffer.
	_FORCE_INLINE_ bool _skeleton_has_data(const Skeleton *p_skeleton) const {
		return use_skeleton_atlas ? p_skeleton->atlas_alloc_size > 0 : !p_skeleton->data.is_empty();
	}
	_FORCE_INLINE_ const float *skeleton_data_ptr(const Skeleton *p_skeleton) const {
		return use_skeleton_atlas ? (skeleton_atlas_data.ptr() + p_skeleton->atlas_offset * 4) : p_skeleton->data.ptr();
	}
	_FORCE_INLINE_ float *skeleton_data_ptr(Skeleton *p_skeleton) {
		return use_skeleton_atlas ? (skeleton_atlas_data.ptr() + p_skeleton->atlas_offset * 4) : p_skeleton->data.ptr();
	}
	void _skeleton_atlas_ensure_capacity(uint32_t p_floats_needed);
	void _skeleton_atlas_upload(uint32_t p_offset_bytes, uint32_t p_size_bytes, const float *p_data);
	void _skeleton_atlas_rebuild_uniform_set();

	enum AttributeLocation {
		ATTRIBUTE_LOCATION_PREV_VERTEX = 12,
		ATTRIBUTE_LOCATION_PREV_NORMAL = 13,
		ATTRIBUTE_LOCATION_PREV_TANGENT = 14
	};

public:
	static MeshStorage *get_singleton();

	MeshStorage();
	virtual ~MeshStorage();

	bool free(RID p_rid);

	RID get_default_rd_storage_buffer() const { return default_rd_storage_buffer; }

	/* MESH API */

	bool owns_mesh(RID p_rid) { return mesh_owner.owns(p_rid); }

	virtual RID mesh_allocate() override;
	virtual void mesh_initialize(RID p_mesh) override;
	virtual void mesh_free(RID p_rid) override;

	virtual void mesh_set_blend_shape_count(RID p_mesh, int p_blend_shape_count) override;

	/// Return stride
	virtual void mesh_add_surface(RID p_mesh, const RenderingServerTypes::SurfaceData &p_surface) override;

	virtual int mesh_get_blend_shape_count(RID p_mesh) const override;

	virtual void mesh_set_blend_shape_mode(RID p_mesh, RSE::BlendShapeMode p_mode) override;
	virtual RSE::BlendShapeMode mesh_get_blend_shape_mode(RID p_mesh) const override;

	virtual void mesh_surface_update_vertex_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) override;
	virtual void mesh_surface_update_attribute_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) override;
	virtual void mesh_surface_update_skin_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) override;
	virtual void mesh_surface_update_index_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) override;

	virtual void mesh_surface_set_material(RID p_mesh, int p_surface, RID p_material) override;
	virtual RID mesh_surface_get_material(RID p_mesh, int p_surface) const override;

	virtual RenderingServerTypes::SurfaceData mesh_get_surface(RID p_mesh, int p_surface) const override;

	virtual RID mesh_surface_get_vertex_buffer_rd_rid(RID p_mesh, int p_surface) const override;
	virtual RID mesh_surface_get_attribute_buffer_rd_rid(RID p_mesh, int p_surface) const override;
	virtual RID mesh_surface_get_skin_buffer_rd_rid(RID p_mesh, int p_surface) const override;
	virtual RID mesh_surface_get_index_buffer_rd_rid(RID p_mesh, int p_surface) const override;

	virtual int mesh_get_surface_count(RID p_mesh) const override;

	virtual void mesh_set_custom_aabb(RID p_mesh, const AABB &p_aabb) override;
	virtual AABB mesh_get_custom_aabb(RID p_mesh) const override;

	virtual AABB mesh_get_aabb(RID p_mesh, RID p_skeleton = RID()) override;
	/// RD backend implements the worker-parallel AABB batch path.
	virtual bool mesh_get_aabb_batch_parallel_supported() const override { return true; }
	/// Evaluates AABB requests through ParallelMeshAABB, using the worker pool
	/// when enabled and the batch is large enough; results stay index-aligned.
	virtual void mesh_get_aabb_batch(const RendererMeshStorage::MeshAABBBatchRequest *p_requests, AABB *r_results, int p_count) override;
	virtual void mesh_set_shadow_mesh(RID p_mesh, RID p_shadow_mesh) override;

	virtual void mesh_set_path(RID p_mesh, const String &p_path) override;
	virtual String mesh_get_path(RID p_mesh) const override;

	virtual void mesh_clear(RID p_mesh) override;
	virtual void mesh_surface_remove(RID p_mesh, int p_surface) override;

	virtual void mesh_debug_usage(List<RenderingServerTypes::MeshInfo> *r_info) override;

	virtual bool mesh_needs_instance(RID p_mesh, bool p_has_skeleton) override;

	_FORCE_INLINE_ const RID *mesh_get_surface_count_and_materials(RID p_mesh, uint32_t &r_surface_count) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		ERR_FAIL_NULL_V(mesh, nullptr);
		r_surface_count = mesh->surface_count;
		if (r_surface_count == 0) {
			return nullptr;
		}
		if (mesh->material_cache.is_empty()) {
			mesh->material_cache.resize(mesh->surface_count);
			for (uint32_t i = 0; i < r_surface_count; i++) {
				mesh->material_cache.write[i] = mesh->surfaces[i]->material;
			}
		}

		return mesh->material_cache.ptr();
	}

	_FORCE_INLINE_ void *mesh_get_surface(RID p_mesh, uint32_t p_surface_index) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		ERR_FAIL_NULL_V(mesh, nullptr);
		ERR_FAIL_UNSIGNED_INDEX_V(p_surface_index, mesh->surface_count, nullptr);

		return mesh->surfaces[p_surface_index];
	}

	_FORCE_INLINE_ RID mesh_get_shadow_mesh(RID p_mesh) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		ERR_FAIL_NULL_V(mesh, RID());

		return mesh->shadow_mesh;
	}

	_FORCE_INLINE_ RSE::PrimitiveType mesh_surface_get_primitive(void *p_surface) {
		Mesh::Surface *surface = reinterpret_cast<Mesh::Surface *>(p_surface);
		return surface->primitive;
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_vertex_count(void *p_surface) {
		Mesh::Surface *surface = reinterpret_cast<Mesh::Surface *>(p_surface);
		return surface->vertex_count;
	}

	_FORCE_INLINE_ bool mesh_surface_has_lod(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->lod_count > 0;
	}

	/**
	 * Returns how many generated LOD levels one mesh surface carries.
	 *
	 * Purpose: Lets the render-list layout cache aggregate per-instance LOD
	 * transition edge lengths without walking the surface LOD data itself.
	 * Parameters: p_surface - opaque Mesh::Surface pointer (non-null).
	 * Returns: Number of generated LOD entries in Surface::lods.
	 * Side effects: None.
	 * Thread safety: Read-only; surface must stay alive on the render thread.
	 * Performance: One inline pointer load.
	 * Limitations: No null/bounds validation; callers already validated the surface.
	 */
	_FORCE_INLINE_ uint32_t mesh_surface_get_lod_count(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->lod_count;
	}

	/**
	 * Returns the LOD screen-size edge length of one generated LOD level.
	 *
	 * Purpose: Supplies the cached render-list layout with the exact edge
	 * lengths used by mesh_surface_get_lod() so per-instance effective LOD can
	 * be evaluated without re-walking every surface each cached frame.
	 * Parameters: p_surface - opaque Mesh::Surface pointer (non-null);
	 * p_lod - zero-based generated LOD index, must be below
	 * mesh_surface_get_lod_count(p_surface).
	 * Returns: LOD transition edge length for that level.
	 * Side effects: None.
	 * Thread safety: Read-only; surface must stay alive on the render thread.
	 * Performance: One inline indexed load.
	 * Limitations: No bounds validation; callers must check the LOD count first.
	 */
	_FORCE_INLINE_ float mesh_surface_get_lod_edge_length(void *p_surface, uint32_t p_lod) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->lods[p_lod].edge_length;
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_vertices_drawn_count(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->index_count ? s->index_count : s->vertex_count;
	}

	_FORCE_INLINE_ AABB mesh_surface_get_aabb(void *p_surface) {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->aabb;
	}

	_FORCE_INLINE_ uint64_t mesh_surface_get_format(void *p_surface) {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->format;
	}

	_FORCE_INLINE_ Vector4 mesh_surface_get_uv_scale(void *p_surface) {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->uv_scale;
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_lod(void *p_surface, float p_model_scale, float p_distance_threshold, float p_mesh_lod_threshold, uint32_t &r_index_count) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);

		int32_t current_lod = -1;
		r_index_count = s->index_count;
		for (uint32_t i = 0; i < s->lod_count; i++) {
			float screen_size = s->lods[i].edge_length * p_model_scale / p_distance_threshold;
			if (screen_size > p_mesh_lod_threshold) {
				break;
			}
			current_lod = i;
		}
		if (current_lod == -1) {
			return 0;
		} else {
			r_index_count = s->lods[current_lod].index_count;
			return current_lod + 1;
		}
	}

	_FORCE_INLINE_ RID mesh_surface_get_index_array(void *p_surface, uint32_t p_lod) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);

		if (p_lod == 0) {
			return s->index_array;
		} else {
			return s->lods[p_lod - 1].index_array;
		}
	}

	/**
	 * Returns the index count of a mesh surface at a given LOD.
	 *
	 * Purpose: Gives the renderer the draw index count without locking or
	 * touching RenderingDevice resources, used to build indirect commands and
	 * to validate cached resolved state.
	 * Parameters: p_surface - opaque Mesh::Surface pointer from a surface
	 * cache; must be non-null. p_lod - LOD index (0 is the base surface, >0
	 * selects the matching entry in Surface::lods).
	 * Returns: Number of indices for that LOD.
	 * Side effects: None.
	 * Thread safety: Read-only; callers must hold whatever lock protects the
	 * surface (the render list runs on the render thread while the surface is
	 * alive).
	 * Performance: O(1), inline, branch on LOD 0; safe in hot paths.
	 * Limitations: No bounds check on p_lod; callers must pass a valid LOD
	 * index already validated by mesh LOD selection.
	 */
	_FORCE_INLINE_ uint32_t mesh_surface_get_lod_index_count(void *p_surface, uint32_t p_lod) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);

		if (p_lod == 0) {
			return s->index_count;
		} else {
			return s->lods[p_lod - 1].index_count;
		}
	}

	/**
	 * Returns whether a mesh surface has a combined GPU-LOD index array.
	 *
	 * Purpose: Reports whether the GPU LOD selector can switch this surface's
	 * LOD inside one indirect command using the combined index buffer.
	 * Parameters: p_surface - opaque Mesh::Surface pointer; must be non-null.
	 * Returns: true when the surface has generated LODs within the profile limit
	 * and a valid combined index array.
	 * Side effects: None.
	 * Thread safety: Read-only; surface lifetime is render-thread owned.
	 * Performance: O(1) field checks.
	 * Limitations: Surfaces with more than GDR::LOD_PROFILE_MAX_LEVELS levels
	 * or without generated LODs return false.
	 */
	_FORCE_INLINE_ bool mesh_surface_has_gpu_lod(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->combined_index_array.is_valid() && s->lod_count > 0 && (s->lod_count + 1u) <= GDR::LOD_PROFILE_MAX_LEVELS;
	}

	/**
	 * Returns the combined GPU-LOD index array of a surface.
	 *
	 * Purpose: Supplies the single index-array binding used by indirect draw
	 * items whose per-instance LOD is selected on the GPU.
	 * Parameters: p_surface - opaque Mesh::Surface pointer; must be non-null.
	 * Returns: Combined index array RID, or invalid when not available.
	 * Side effects: None.
	 * Thread safety: Read-only.
	 * Performance: O(1) field read.
	 * Limitations: Only valid while the owning mesh surface is alive.
	 */
	_FORCE_INLINE_ RID mesh_surface_get_gpu_lod_index_array(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->combined_index_array;
	}

	/**
	 * Returns the base LOD index count of a surface.
	 *
	 * Purpose: Fills the command template's fallback index count for GPU-LOD
	 * surfaces; the culling compute shader overwrites it per selected LOD.
	 * Parameters: p_surface - opaque Mesh::Surface pointer; must be non-null.
	 * Returns: Number of indices in the base LOD.
	 * Side effects: None.
	 * Thread safety: Read-only.
	 * Performance: O(1) field read.
	 * Limitations: None.
	 */
	_FORCE_INLINE_ uint32_t mesh_surface_get_gpu_lod_base_index_count(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->index_count;
	}

	/**
	 * Fills the GPU LOD profile for a mesh surface.
	 *
	 * Purpose: Copies the static per-level edge lengths, index counts and
	 * combined-index-buffer first indices used by the culling compute shader
	 * to perform the same LOD selection as mesh_surface_get_lod().
	 * Parameters: p_surface - opaque Mesh::Surface pointer; r_level_count -
	 * number of levels (base + generated LODs); r_edge_length - output array
	 * of size GDR::LOD_PROFILE_MAX_LEVELS (level 0 unused); r_index_count -
	 * output per-level index counts; r_first_index - output per-level first
	 * index in the combined index buffer. Callers must size outputs to
	 * GDR::LOD_PROFILE_MAX_LEVELS.
	 * Returns: true when the profile was filled.
	 * Side effects: Writes the output arrays.
	 * Thread safety: Read-only over the surface; caller owns output memory.
	 * Performance: Linear in the number of generated LODs (small).
	 * Limitations: Returns false for unsupported surfaces; output untouched.
	 */
	bool mesh_surface_get_gpu_lod_profile(void *p_surface, uint32_t &r_level_count, float *r_edge_length, uint32_t *r_index_count, uint32_t *r_first_index) const;

	/**
	 * Returns the cache generation of a mesh surface.
	 *
	 * Purpose: Lets the GDR resolved-state cache detect when a surface's
	 * vertex arrays or cached versions were invalidated (batch conversion,
	 * version release) and must be re-resolved.
	 * Parameters: p_surface - opaque Mesh::Surface pointer; must be non-null.
	 * Returns: Monotonic generation value bumped whenever the surface's
	 * vertex/index cache state is invalidated.
	 * Side effects: None.
	 * Thread safety: Read-only; the generation is updated under the surface
	 * version lock or during single-threaded mesh updates.
	 * Performance: O(1), inline; safe in hot paths.
	 * Limitations: No lock is taken here; callers rely on the render-thread
	 * lifetime guarantees for the surface.
	 */
	_FORCE_INLINE_ uint64_t mesh_surface_get_cache_generation(void *p_surface) const {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		return s->cache_generation;
	}

	/**
	 * Returns the process-wide mesh surface cache generation counter.
	 *
	 * Purpose: Lets renderers invalidate persistent command streams that hold
	 * vertex-array RIDs when any surface cache generation is bumped (skinning
	 * pool resizes, batch-version releases, surface changes).
	 * Parameters: None.
	 * Returns: Monotonic counter advanced whenever a surface cache_generation is
	 * assigned. Comparing it across frames detects any invalidation without
	 * scanning surfaces.
	 * Side effects: None.
	 * Thread safety: Read-only; atomic load, safe from the render thread.
	 * Performance: O(1) relaxed atomic load; intended for coarse per-frame or
	 * per-render-list checks, not per-element loops.
	 * Limitations: Global rather than per-surface; may invalidate persistent
	 * streams more often than strictly necessary when unrelated surfaces change.
	 */
	uint64_t mesh_surface_cache_generation_global() const;

	_FORCE_INLINE_ void mesh_surface_get_vertex_arrays_and_format(void *p_surface, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format) {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);

		s->version_lock.lock();

		//there will never be more than, at much, 3 or 4 versions, so iterating is the fastest way

		for (uint32_t i = 0; i < s->version_count; i++) {
			if (s->versions[i].input_mask != p_input_mask || s->versions[i].input_motion_vectors != p_input_motion_vectors || s->versions[i].point_size_emulated != p_point_size_emulated) {
				// Find the version that matches the inputs required.
				continue;
			}

			//we have this version, hooray
			r_vertex_format = s->versions[i].vertex_format;
			r_vertex_array_rd = s->versions[i].vertex_array;
			s->version_lock.unlock();
			return;
		}

		uint32_t version = s->version_count;
		s->version_count++;
		s->versions = (Mesh::Surface::Version *)memrealloc(s->versions, sizeof(Mesh::Surface::Version) * s->version_count);

		_mesh_surface_generate_version_for_input_mask(s->versions[version], s, p_input_mask, p_input_motion_vectors, p_point_size_emulated);

		r_vertex_format = s->versions[version].vertex_format;
		r_vertex_array_rd = s->versions[version].vertex_array;

		s->version_lock.unlock();
	}

	/**
	 * Resolves the vertex array, vertex format and base vertex for a mesh
	 * instance surface.
	 *
	 * Purpose: Selects the shared M4 batched vertex pool when eligible and
	 * falls back to the per-instance legacy versions otherwise, hiding the
	 * batched/legacy split from render-list code.
	 * Parameters: p_mesh_instance - RID of the MeshInstance. p_surface_index
	 * - surface index within its mesh. p_input_mask - vertex attribute mask
	 * required by the shader. p_input_motion_vectors - whether the pass needs
	 * previous-frame data. p_point_size_emulated - whether point size is
	 * emulated by the shader. r_vertex_array_rd - output vertex array RID.
	 * r_vertex_format - output vertex format id. r_base_vertex - optional
	 * output base vertex offset into a shared pool. r_shared_batch_vao -
	 * optional output set to true when the returned array is the shared
	 * batched pool (stable across frames), false otherwise.
	 * Returns: Nothing; results are written through the output parameters.
	 * Side effects: May populate the per-surface version cache or the batched
	 * shared VAO cache (thread-local), and may allocate GPU vertex arrays.
	 * Thread safety: Caller must be on the render thread with the mesh
	 * instance alive; internal surface version updates are lock-protected.
	 * Performance: Hot path; one thread-local direct-mapped lookup for batched
	 * instances, otherwise a short scan over cached surface versions.
	 * Limitations: Errors out on invalid mesh instance or surface index;
	 * motion-vector passes cannot use the shared batched pool.
	 */
	_FORCE_INLINE_ void mesh_instance_surface_get_vertex_arrays_and_format(RID p_mesh_instance, uint64_t p_surface_index, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format, uint32_t *r_base_vertex = nullptr, bool *r_shared_batch_vao = nullptr) {
		if (r_shared_batch_vao != nullptr) {
			*r_shared_batch_vao = false;
		}
		MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
		ERR_FAIL_NULL(mi);
		Mesh *mesh = mi->mesh;
		ERR_FAIL_UNSIGNED_INDEX(p_surface_index, mesh->surface_count);

		MeshInstance::Surface *mis = &mi->surfaces[p_surface_index];
		Mesh::Surface *s = mesh->surfaces[p_surface_index];
		if (r_base_vertex != nullptr) {
			*r_base_vertex = 0;
		}

		// M4 batched instances draw from a shared interleaved pool: all instances of
		// a surface share one vertex array and the instance's slice is selected by
		// the draw's base vertex (slot * vertex_count). Motion-vector viewports fall
		// back to the per-instance legacy buffers (converted before draw).
		if (mis->batch_slot != UINT32_MAX && !p_input_motion_vectors && s->batch_shared_vao_eligible &&
				!(p_input_mask & ((1ULL << RSE::ARRAY_BONES) | (1ULL << RSE::ARRAY_WEIGHTS)))) {
			if (r_shared_batch_vao != nullptr) {
				*r_shared_batch_vao = true;
			}
			struct BatchVertexCacheEntry {
				const Mesh::Surface *surface = nullptr;
				uint64_t generation = 0;
				uint64_t input_mask = 0;
				RD::VertexFormatID vertex_format = 0;
				RID vertex_array;
				bool point_size_emulated = false;
			};
			static thread_local BatchVertexCacheEntry batch_cache[128];
			uintptr_t cache_key = reinterpret_cast<uintptr_t>(s) >> 5;
			cache_key ^= p_input_mask * 0x9E3779B97F4A7C15ull;
			cache_key ^= p_point_size_emulated ? 0xA5A5A5A5A5A5A5A5ull : 0ull;
			BatchVertexCacheEntry &cache_entry = batch_cache[(cache_key ^ (cache_key >> 17)) & 127];
			if (cache_entry.surface == s && cache_entry.generation == s->cache_generation && cache_entry.input_mask == p_input_mask && cache_entry.point_size_emulated == p_point_size_emulated) {
				r_vertex_format = cache_entry.vertex_format;
				r_vertex_array_rd = cache_entry.vertex_array;
			} else {
				_mesh_surface_get_batch_version(s, p_input_mask, p_input_motion_vectors, p_point_size_emulated, r_vertex_array_rd, r_vertex_format);
				cache_entry.surface = s;
				cache_entry.generation = s->cache_generation;
				cache_entry.input_mask = p_input_mask;
				cache_entry.point_size_emulated = p_point_size_emulated;
				cache_entry.vertex_format = r_vertex_format;
				cache_entry.vertex_array = r_vertex_array_rd;
			}
			if (r_base_vertex != nullptr) {
				*r_base_vertex = mis->batch_slot * s->vertex_count;
			}
			return;
		}

		uint32_t current_buffer = mis->current_buffer;

		// Using the previous buffer is only allowed if the surface was updated this frame and motion vectors are required.
		uint32_t previous_buffer = p_input_motion_vectors && (RSG::rasterizer->get_frame_number() == mis->last_change) ? mis->previous_buffer : current_buffer;

		s->version_lock.lock();

		//there will never be more than, at much, 3 or 4 versions, so iterating is the fastest way

		for (uint32_t i = 0; i < mis->version_count; i++) {
			if (mis->versions[i].input_mask != p_input_mask || mis->versions[i].input_motion_vectors != p_input_motion_vectors) {
				// Find the version that matches the inputs required.
				continue;
			}

			if (mis->versions[i].current_buffer != current_buffer || mis->versions[i].previous_buffer != previous_buffer) {
				// Find the version that corresponds to the correct buffers that should be used.
				continue;
			}

			//we have this version, hooray
			r_vertex_format = mis->versions[i].vertex_format;
			r_vertex_array_rd = mis->versions[i].vertex_array;
			s->version_lock.unlock();
			return;
		}

		uint32_t version = mis->version_count;
		mis->version_count++;
		mis->versions = (Mesh::Surface::Version *)memrealloc(mis->versions, sizeof(Mesh::Surface::Version) * mis->version_count);

		_mesh_surface_generate_version_for_input_mask(mis->versions[version], s, p_input_mask, p_input_motion_vectors, p_point_size_emulated, mis, current_buffer, previous_buffer, mis->batch_slot != UINT32_MAX && !p_input_motion_vectors);

		r_vertex_format = mis->versions[version].vertex_format;
		r_vertex_array_rd = mis->versions[version].vertex_array;

		s->version_lock.unlock();
	}

	_FORCE_INLINE_ RID mesh_get_default_rd_buffer(DefaultRDBuffer p_buffer) {
		ERR_FAIL_INDEX_V(p_buffer, DEFAULT_RD_BUFFER_MAX, RID());
		return mesh_default_rd_buffers[p_buffer];
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_render_pass_index(RID p_mesh, uint32_t p_surface_index, uint64_t p_render_pass, uint32_t *r_index) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		Mesh::Surface *s = mesh->surfaces[p_surface_index];

		if (s->render_pass != p_render_pass) {
			(*r_index)++;
			s->render_pass = p_render_pass;
			s->render_index = *r_index;
		}

		return s->render_index;
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_multimesh_render_pass_index(RID p_mesh, uint32_t p_surface_index, uint64_t p_render_pass, uint32_t *r_index) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		Mesh::Surface *s = mesh->surfaces[p_surface_index];

		if (s->multimesh_render_pass != p_render_pass) {
			(*r_index)++;
			s->multimesh_render_pass = p_render_pass;
			s->multimesh_render_index = *r_index;
		}

		return s->multimesh_render_index;
	}

	_FORCE_INLINE_ uint32_t mesh_surface_get_particles_render_pass_index(RID p_mesh, uint32_t p_surface_index, uint64_t p_render_pass, uint32_t *r_index) {
		Mesh *mesh = mesh_owner.get_or_null(p_mesh);
		Mesh::Surface *s = mesh->surfaces[p_surface_index];

		if (s->particles_render_pass != p_render_pass) {
			(*r_index)++;
			s->particles_render_pass = p_render_pass;
			s->particles_render_index = *r_index;
		}

		return s->particles_render_index;
	}

	_FORCE_INLINE_ RD::VertexFormatID mesh_surface_get_vertex_format(void *p_surface, uint64_t p_input_mask, bool p_instanced_surface, bool p_input_motion_vectors, bool p_point_size_emulated) {
		Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
		uint32_t position_stride = 0;
		return _mesh_surface_generate_vertex_format(s->format, p_input_mask, p_instanced_surface, p_input_motion_vectors, p_point_size_emulated, position_stride);
	}

	Dependency *mesh_get_dependency(RID p_mesh) const;

	/* MESH INSTANCE API */

	bool owns_mesh_instance(RID p_rid) const { return mesh_instance_owner.owns(p_rid); }

	virtual RID mesh_instance_create(RID p_base) override;
	virtual void mesh_instance_free(RID p_rid) override;
	virtual void mesh_instance_set_skeleton(RID p_mesh_instance, RID p_skeleton) override;
	virtual void mesh_instance_set_blend_shape_weight(RID p_mesh_instance, int p_shape, float p_weight) override;
	virtual void mesh_instance_check_for_update(RID p_mesh_instance) override;
	virtual void mesh_instance_set_canvas_item_transform(RID p_mesh_instance, const Transform2D &p_transform) override;
	virtual void update_mesh_instances() override;

	/* MULTIMESH API */

	bool owns_multimesh(RID p_rid) { return multimesh_owner.owns(p_rid); }

	virtual RID _multimesh_allocate() override;
	virtual void _multimesh_initialize(RID p_multimesh) override;
	virtual void _multimesh_free(RID p_rid) override;

	virtual void _multimesh_allocate_data(RID p_multimesh, int p_instances, RSE::MultimeshTransformFormat p_transform_format, bool p_use_colors = false, bool p_use_custom_data = false, bool p_use_indirect = false) override;
	virtual int _multimesh_get_instance_count(RID p_multimesh) const override;

	virtual void _multimesh_set_mesh(RID p_multimesh, RID p_mesh) override;
	virtual void _multimesh_instance_set_transform(RID p_multimesh, int p_index, const Transform3D &p_transform) override;
	virtual void _multimesh_instance_set_transform_2d(RID p_multimesh, int p_index, const Transform2D &p_transform) override;
	virtual void _multimesh_instance_set_color(RID p_multimesh, int p_index, const Color &p_color) override;
	virtual void _multimesh_instance_set_custom_data(RID p_multimesh, int p_index, const Color &p_color) override;

	virtual RID _multimesh_get_mesh(RID p_multimesh) const override;

	virtual Transform3D _multimesh_instance_get_transform(RID p_multimesh, int p_index) const override;
	virtual Transform2D _multimesh_instance_get_transform_2d(RID p_multimesh, int p_index) const override;
	virtual Color _multimesh_instance_get_color(RID p_multimesh, int p_index) const override;
	virtual Color _multimesh_instance_get_custom_data(RID p_multimesh, int p_index) const override;

	virtual void _multimesh_set_buffer(RID p_multimesh, const Vector<float> &p_buffer) override;
	virtual RID _multimesh_get_command_buffer_rd_rid(RID p_multimesh) const override;
	virtual RID _multimesh_get_buffer_rd_rid(RID p_multimesh) const override;
	virtual Vector<float> _multimesh_get_buffer(RID p_multimesh) const override;

	virtual void _multimesh_set_visible_instances(RID p_multimesh, int p_visible) override;
	virtual int _multimesh_get_visible_instances(RID p_multimesh) const override;

	virtual void _multimesh_set_custom_aabb(RID p_multimesh, const AABB &p_aabb) override;
	virtual AABB _multimesh_get_custom_aabb(RID p_multimesh) const override;

	virtual AABB _multimesh_get_aabb(RID p_multimesh) override;

	virtual MultiMeshInterpolator *_multimesh_get_interpolator(RID p_multimesh) const override;

	void _update_dirty_multimeshes();
	void _multimesh_get_motion_vectors_offsets(RID p_multimesh, uint32_t &r_current_offset, uint32_t &r_prev_offset);
	bool _multimesh_uses_motion_vectors_offsets(RID p_multimesh);
	bool _multimesh_uses_motion_vectors(RID p_multimesh);

	_FORCE_INLINE_ bool multimesh_uses_indirect(RID p_multimesh) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		ERR_FAIL_NULL_V(multimesh, false);
		return multimesh->indirect;
	}

	_FORCE_INLINE_ RSE::MultimeshTransformFormat multimesh_get_transform_format(RID p_multimesh) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		ERR_FAIL_NULL_V(multimesh, RSE::MULTIMESH_TRANSFORM_3D);
		return multimesh->xform_format;
	}

	_FORCE_INLINE_ bool multimesh_uses_colors(RID p_multimesh) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		ERR_FAIL_NULL_V(multimesh, false);
		return multimesh->uses_colors;
	}

	_FORCE_INLINE_ bool multimesh_uses_custom_data(RID p_multimesh) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		ERR_FAIL_NULL_V(multimesh, false);
		return multimesh->uses_custom_data;
	}

	_FORCE_INLINE_ uint32_t multimesh_get_instances_to_draw(RID p_multimesh) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		ERR_FAIL_NULL_V(multimesh, 0);
		if (multimesh->visible_instances >= 0) {
			return multimesh->visible_instances;
		}
		return multimesh->instances;
	}

	_FORCE_INLINE_ RID multimesh_get_3d_uniform_set(RID p_multimesh, RID p_shader, uint32_t p_set) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		if (multimesh == nullptr) {
			return RID();
		}
		if (!multimesh->uniform_set_3d.is_valid()) {
			if (!multimesh->buffer.is_valid()) {
				return RID();
			}
			Vector<RD::Uniform> uniforms;
			RD::Uniform u;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.binding = 0;
			u.append_id(multimesh->buffer);
			uniforms.push_back(u);
			multimesh->uniform_set_3d = RD::get_singleton()->uniform_set_create(uniforms, p_shader, p_set);
		}

		return multimesh->uniform_set_3d;
	}

	_FORCE_INLINE_ RID multimesh_get_2d_uniform_set(RID p_multimesh, RID p_shader, uint32_t p_set) const {
		MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
		if (multimesh == nullptr) {
			return RID();
		}
		if (!multimesh->uniform_set_2d.is_valid()) {
			if (!multimesh->buffer.is_valid()) {
				return RID();
			}
			Vector<RD::Uniform> uniforms;
			RD::Uniform u;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.binding = 0;
			u.append_id(multimesh->buffer);
			uniforms.push_back(u);
			multimesh->uniform_set_2d = RD::get_singleton()->uniform_set_create(uniforms, p_shader, p_set);
		}

		return multimesh->uniform_set_2d;
	}

	Dependency *multimesh_get_dependency(RID p_multimesh) const;

	/* SKELETON API */

	bool owns_skeleton(RID p_rid) const { return skeleton_owner.owns(p_rid); }

	virtual RID skeleton_allocate() override;
	virtual void skeleton_initialize(RID p_skeleton) override;
	virtual void skeleton_free(RID p_rid) override;

	virtual void skeleton_allocate_data(RID p_skeleton, int p_bones, bool p_2d_skeleton = false) override;
	virtual void skeleton_set_base_transform_2d(RID p_skeleton, const Transform2D &p_base_transform) override;
	virtual int skeleton_get_bone_count(RID p_skeleton) const override;
	virtual void skeleton_bone_set_transform(RID p_skeleton, int p_bone, const Transform3D &p_transform) override;
	virtual void skeleton_bone_set_transforms(RID p_skeleton, const Vector<Transform3D> &p_transforms) override;
	virtual Transform3D skeleton_bone_get_transform(RID p_skeleton, int p_bone) const override;
	virtual void skeleton_bone_set_transform_2d(RID p_skeleton, int p_bone, const Transform2D &p_transform) override;
	virtual Transform2D skeleton_bone_get_transform_2d(RID p_skeleton, int p_bone) const override;

	virtual void skeleton_update_dependency(RID p_skeleton, DependencyTracker *p_instance) override;

	/**
	 * Marks a skeleton as GPU-animated for the current frame.
	 *
	 * Purpose: Tells MeshStorage that the skeleton atlas slot was written by the
	 * animation compute shader, so the dirty-skeleton pass bumps the version
	 * for M4 batched skinning without uploading the stale CPU mirror.
	 * Parameters: p_skeleton - renderer skeleton RID.
	 * Returns: Nothing.
	 * Side effects: Sets Skeleton::gpu_animated and queues the skeleton dirty.
	 * Thread safety: Render-thread only (called through RenderingServer queue).
	 * Performance: O(1).
	 * Limitations: Requires skeleton atlas mode.
	 */
	virtual void skeleton_mark_gpu_animated(RID p_skeleton) override;

	/**
	 * Returns whether a skeleton's atlas slot is currently GPU-animated.
	 *
	 * Purpose: Lets dirty-instance updates skip CPU AABB computation when GPU
	 * animation and GPU bounds own the instance.
	 * Parameters: p_skeleton - renderer skeleton RID.
	 * Returns: true when the skeleton's atlas slot is GPU-owned.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) lookup.
	 * Limitations: False for invalid skeletons.
	 */
	bool skeleton_is_gpu_animated(RID p_skeleton) const;

	/**
	 * Returns a skeleton's atlas vec4 offset when atlas-backed.
	 *
	 * Purpose: Supplies the GPU AABB compute pass with the skeleton atlas slot.
	 * Parameters: p_skeleton - renderer skeleton RID; r_offset - output vec4 offset.
	 * Returns: true when the skeleton has a live atlas slot.
	 * Side effects: Writes r_offset on success.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) lookup.
	 * Limitations: Returns false outside atlas mode or before allocation.
	 */
	bool skeleton_get_atlas_offset(RID p_skeleton, uint32_t &r_offset) const;

	/** Returns true when skeleton atlas mode is active. */
	bool is_skeleton_atlas_enabled() const { return use_skeleton_atlas; }

	/** Returns the current skeleton atlas buffer RID. */
	RID get_skeleton_atlas_buffer() const { return skeleton_atlas_buffer; }

	/**
	 * Returns the GPU global-pose mirror buffer for GPU-animated skeletons.
	 *
	 * Purpose: Supplies the GDR attachment transform/AABB compute pass with
	 * skeleton-space global pose transforms written by gdr_animation.glsl.
	 * Parameters: None.
	 * Returns: Storage buffer RID, or invalid before the atlas is allocated.
	 * Side effects: None.
	 * Thread safety: Render-thread read.
	 * Performance: O(1).
	 * Limitations: Mirrors skeleton_atlas_buffer capacity/layout; entries are
	 * only written for skeletons evaluated by the GPU animation stage.
	 */
	RID get_skeleton_global_buffer() const { return skeleton_global_buffer; }

	/** Returns a generation bumped whenever the atlas buffer RID changes. */
	uint64_t get_skeleton_atlas_buffer_generation() const { return skeleton_atlas_buffer_generation; }

	/** Returns a generation bumped whenever skeleton atlas offsets change. */
	uint64_t get_skeleton_atlas_layout_generation() const { return skeleton_atlas_layout_generation; }

	/* GPU ANIMATION API */

	virtual RID bonevat_asset_allocate() override;
	virtual void bonevat_asset_initialize(RID p_rid) override;
	virtual void bonevat_asset_update(RID p_asset, int p_width, int p_height, const Vector<float> &p_texels, const Vector<int> &p_clip_row_offsets, const Vector<int> &p_clip_frame_counts, const Vector<float> &p_clip_sample_rates, const Vector<int> &p_clip_looping) override;
	virtual void bonevat_animation_instance_setup(RID p_instance, RID p_asset, int p_clip_index, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, RID p_skeleton, const Vector<float> &p_bind_pose) override;
	virtual RID gdr_animation_clip_allocate() override;
	virtual void gdr_animation_clip_initialize(RID p_rid) override;
	virtual void gdr_animation_clip_update(RID p_clip, int p_track_count, const Vector<int> &p_headers, const Vector<float> &p_keys) override;
	virtual RID gdr_animation_instance_allocate() override;
	virtual void gdr_animation_instance_initialize(RID p_rid) override;
	virtual void gdr_animation_instance_setup(RID p_instance, RID p_clip, int p_bone_count, const Vector<int> &p_parents, const Vector<int> &p_track_ids, const Vector<float> &p_init_pose, RID p_skeleton, const Vector<float> &p_bind_pose) override;
	virtual void gdr_animation_evaluate_batch(const Vector<RID> &p_instances, const Vector<float> &p_times) override;
	virtual void gdr_animation_instance_set_attachment_mask(RID p_instance, uint64_t p_bone_mask) override;
	virtual void gdr_animation_update_vat_attachments(const Vector<RID> &p_instances, const Vector<float> &p_times) override;

	/** Returns true when at least one GPU animation instance has been set up. */
	bool gdr_animation_has_instances() const { return !gdr_anim_instance_infos.is_empty(); }

	/**
	 * Builds one surface's CPU-side GPU AABB profile data.
	 *
	 * Purpose: Extracts the exact bone AABBs/transform used by mesh_get_aabb()
	 * so RenderForwardClustered can upload a static GPU profile.
	 * Parameters: p_mesh - mesh RID; p_surface - surface index; r_mode - 0 for
	 * bone entries, 1 for static surface AABB; r_skeleton_to_mesh - post-union
	 * transform; r_static_aabb - static surface AABB for mode 1; r_bone_indices /
	 * r_bone_aabbs - skeleton-space bone entries for mode 0.
	 * Returns: true when valid data was produced.
	 * Side effects: Overwrites output parameters.
	 * Thread safety: Render-thread only.
	 * Performance: O(surface bone count); profile rebuild path only.
	 * Limitations: Mirrors mesh_get_aabb() active-bone/fallback rules.
	 */
	bool mesh_build_gpu_aabb_surface(RID p_mesh, int p_surface, int &r_mode, Transform3D &r_skeleton_to_mesh, AABB &r_static_aabb, LocalVector<int> &r_bone_indices, LocalVector<AABB> &r_bone_aabbs) const;

	/**
	 * Returns a mesh's GPU AABB profile version.
	 *
	 * Purpose: Detects mesh surface changes so cached GPU AABB profiles refresh.
	 * Parameters: p_mesh - mesh RID.
	 * Returns: Version counter (0 for invalid meshes).
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Only tracks surface add/remove/clear changes.
	 */
	uint64_t mesh_get_gpu_aabb_version(RID p_mesh) const;

	void _update_dirty_skeletons();

	/**
	 * Begins accumulating renderer-published animation LOD levels for one frame.
	 *
	 * Purpose: Clears the touched-skeleton scratch list and bumps the publish
	 * frame stamp before the main render list walks visible instances.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Clears touch vectors; updates frame stamp.
	 * Thread safety: Render thread only.
	 * Performance: O(1) plus clearing vector sizes (capacity retained).
	 * Limitations: Must be paired with skeleton_animation_lod_end_publish().
	 */
	void skeleton_animation_lod_begin_publish();

	/**
	 * Records one visible skinned skeleton's selected mesh LOD level.
	 *
	 * Purpose: Aggregates the minimum (highest detail) selected mesh LOD level
	 * across mesh instances/surfaces sharing a skeleton for this publish frame.
	 * Parameters: p_skeleton - renderer skeleton RID; p_lod_level - selected
	 * existing mesh LOD index for this visible instance/surface.
	 * Returns: Nothing.
	 * Side effects: Inserts/updates the slot in the frame batch, caches the
	 * last touched skeleton pointer, assigns a dense GDR slot on first touch and
	 * updates the Skeleton mirror fields.
	 * Thread safety: Render thread only.
	 * Performance: Cached pointer check for consecutive mesh parts sharing a
	 * skeleton; one RID lookup/slot allocation only on skeleton change or first
	 * touch, O(1) subsequent updates.
	 * Limitations: Invalid skeleton RIDs are ignored; slot exhaustion drops the
	 * touch (visibility falls back to UNKNOWN/full-rate).
	 */
	void skeleton_animation_lod_touch(RID p_skeleton, uint32_t p_lod_level);

	/**
	 * Publishes the frame's touched skeleton LOD levels to GDR.
	 *
	 * Purpose: Makes the batch visible to the main-thread animation scheduler;
	 * skeletons absent from this batch become off-screen in the new epoch.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Calls GDR's lock-free seqlock snapshot publish; clears batch
	 * vectors while retaining capacity.
	 * Thread safety: Render thread only.
	 * Performance: O(touched skeletons) array-indexed slot stores once per main
	 * list fill; no hashing or allocation.
	 * Limitations: Must follow begin_publish/touch calls.
	 */
	void skeleton_animation_lod_end_publish();

	_FORCE_INLINE_ bool skeleton_is_valid(RID p_skeleton) {
		return skeleton_owner.get_or_null(p_skeleton) != nullptr;
	}

	_FORCE_INLINE_ RID skeleton_get_3d_uniform_set(RID p_skeleton, RID p_shader, uint32_t p_set) const {
		Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
		ERR_FAIL_NULL_V(skeleton, RID());
		if (skeleton->size == 0) {
			return RID();
		}
		if (skeleton->use_2d) {
			return RID();
		}
		if (use_skeleton_atlas) {
			// Atlas mode: all bone data lives in the shared atlas buffer.
			if (!skeleton_atlas_uniform_set_3d.is_valid() && skeleton_atlas_buffer.is_valid()) {
				Vector<RD::Uniform> uniforms;
				RD::Uniform u;
				u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
				u.binding = 0;
				u.append_id(skeleton_atlas_buffer);
				uniforms.push_back(u);
				skeleton_atlas_uniform_set_3d = RD::get_singleton()->uniform_set_create(uniforms, p_shader, p_set);
			}
			return skeleton_atlas_uniform_set_3d;
		}
		if (!skeleton->uniform_set_3d.is_valid()) {
			Vector<RD::Uniform> uniforms;
			RD::Uniform u;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.binding = 0;
			u.append_id(skeleton->buffer);
			uniforms.push_back(u);
			skeleton->uniform_set_3d = RD::get_singleton()->uniform_set_create(uniforms, p_shader, p_set);
		}

		return skeleton->uniform_set_3d;
	}
};

} // namespace RendererRD
