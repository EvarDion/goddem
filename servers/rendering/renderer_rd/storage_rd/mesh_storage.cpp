/**************************************************************************/
/*  mesh_storage.cpp                                                      */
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

#include "mesh_storage.h"

#include <atomic>

#include "core/config/project_settings.h"
#include "core/goddem/gdr/animation_scheduler.h"
#include "core/profiling/profiling.h"
#include "main/runtime_profiler.h"
#include "main/gpu_transaction_profiler.h"
#include "servers/rendering/parallel_mesh_aabb.h"
#include "servers/rendering/renderer_viewport.h"
#include "servers/rendering/rendering_server.h"
#include "servers/rendering/rendering_server_types.h"

using namespace RendererRD;

enum SkeletonAtlasMode {
	SKELETON_ATLAS_MODE_AUTO,
	SKELETON_ATLAS_MODE_DISABLED,
	SKELETON_ATLAS_MODE_ENABLED,
};

MeshStorage *MeshStorage::singleton = nullptr;

static std::atomic<uint64_t> s_surface_cache_generation = { 1 };

MeshStorage *MeshStorage::get_singleton() {
	return singleton;
}

MeshStorage::MeshStorage() {
	singleton = this;

	default_rd_storage_buffer = RD::get_singleton()->storage_buffer_create(sizeof(uint32_t) * 4);

	//default rd buffers
	{
		Vector<uint8_t> buffer;
		{
			buffer.resize(sizeof(float) * 3);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 0.0;
				fptr[1] = 0.0;
				fptr[2] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_VERTEX] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //normal
			buffer.resize(sizeof(float) * 3);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 1.0;
				fptr[1] = 0.0;
				fptr[2] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_NORMAL] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //tangent
			buffer.resize(sizeof(float) * 4);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 1.0;
				fptr[1] = 0.0;
				fptr[2] = 0.0;
				fptr[3] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_TANGENT] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //color
			buffer.resize(sizeof(float) * 4);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 1.0;
				fptr[1] = 1.0;
				fptr[2] = 1.0;
				fptr[3] = 1.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_COLOR] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //tex uv 1
			buffer.resize(sizeof(float) * 2);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 0.0;
				fptr[1] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_TEX_UV] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}
		{ //tex uv 2
			buffer.resize(sizeof(float) * 2);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 0.0;
				fptr[1] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_TEX_UV2] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		for (int i = 0; i < RSE::ARRAY_CUSTOM_COUNT; i++) {
			buffer.resize(sizeof(float) * 4);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 0.0;
				fptr[1] = 0.0;
				fptr[2] = 0.0;
				fptr[3] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_CUSTOM0 + i] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //bones
			buffer.resize(sizeof(uint32_t) * 4);
			{
				uint8_t *w = buffer.ptrw();
				uint32_t *fptr = reinterpret_cast<uint32_t *>(w);
				fptr[0] = 0;
				fptr[1] = 0;
				fptr[2] = 0;
				fptr[3] = 0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_BONES] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}

		{ //weights
			buffer.resize(sizeof(float) * 4);
			{
				uint8_t *w = buffer.ptrw();
				float *fptr = reinterpret_cast<float *>(w);
				fptr[0] = 0.0;
				fptr[1] = 0.0;
				fptr[2] = 0.0;
				fptr[3] = 0.0;
			}
			mesh_default_rd_buffers[DEFAULT_RD_BUFFER_WEIGHTS] = RD::get_singleton()->vertex_buffer_create(buffer.size(), buffer);
		}
	}

	{
		Vector<String> skeleton_modes;
		skeleton_modes.push_back("\n#define MODE_2D\n");
		skeleton_modes.push_back("");
		skeleton_modes.push_back("\n#define MODE_BATCHED\n");

		skeleton_shader.shader.initialize(skeleton_modes);
		skeleton_shader.version = skeleton_shader.shader.version_create();
		for (int i = 0; i < SkeletonShader::SHADER_MODE_MAX; i++) {
			skeleton_shader.version_shader[i] = skeleton_shader.shader.version_get_shader(skeleton_shader.version, i);
			skeleton_shader.pipeline[i] = RD::get_singleton()->compute_pipeline_create(skeleton_shader.version_shader[i]);
		}

		{
			Vector<RD::Uniform> uniforms;
			{
				RD::Uniform u;
				u.binding = 0;
				u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
				u.append_id(default_rd_storage_buffer);
				uniforms.push_back(u);
			}
			skeleton_shader.default_skeleton_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[0], SkeletonShader::UNIFORM_SET_SKELETON);
		}
	}

	// GDR GPU animation compute shader: evaluates linear transform tracks, FK
	// and skin compose directly into the skeleton atlas.
	{
		Vector<String> modes;
		modes.push_back("\n");
		gdr_animation_shader.initialize(modes, "", Vector<RD::PipelineImmutableSampler>(), Vector<uint64_t>());
		gdr_animation_shader_version = gdr_animation_shader.version_create();
		gdr_animation_pipeline = RD::get_singleton()->compute_pipeline_create(gdr_animation_shader.version_get_shader(gdr_animation_shader_version, 0));
	}

	// Lightweight per-frame VAT attachment-bone pose pass. Updates only
	// BoneAttachment-driven bones in the global-pose mirror so props stay
	// synchronized with smoothly advancing batched VAT avatars even when
	// animation LOD skips full skeleton evaluation.
	{
		Vector<String> modes;
		modes.push_back("\n");
		gdr_attachment_pose_shader.initialize(modes, "", Vector<RD::PipelineImmutableSampler>(), Vector<uint64_t>());
		gdr_attachment_pose_shader_version = gdr_attachment_pose_shader.version_create();
		gdr_attachment_pose_pipeline = RD::get_singleton()->compute_pipeline_create(gdr_attachment_pose_shader.version_get_shader(gdr_attachment_pose_shader_version, 0));
	}

	// The skeleton atlas collapses per-skeleton uploads into one bulk upload and
	// enables M4 batched compute skinning. WebGPU writes it directly; other RD
	// drivers use the staging path, so they are opt-in through the project setting.
	{
		const int skeleton_atlas_mode = GLOBAL_GET("rendering/skinning/skeleton_atlas_mode");
		use_skeleton_atlas = skeleton_atlas_mode == SKELETON_ATLAS_MODE_ENABLED ||
				(skeleton_atlas_mode == SKELETON_ATLAS_MODE_AUTO && RD::get_singleton()->supports_buffer_direct_write());
	}
#ifndef REAL_T_IS_DOUBLE
	if (!use_skeleton_atlas) {
		GDR::set_stage_capability(GDR::STAGE_GPU_ANIMATION, false);
	}
#endif
}

MeshStorage::~MeshStorage() {
	//def buffers
	for (int i = 0; i < DEFAULT_RD_BUFFER_MAX; i++) {
		RD::get_singleton()->free_rid(mesh_default_rd_buffers[i]);
	}

	skeleton_shader.shader.version_free(skeleton_shader.version);

	if (gdr_animation_shader_version.is_valid()) {
		gdr_animation_shader.version_free(gdr_animation_shader_version);
	}
	if (gdr_animation_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_animation_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_animation_uniform_set);
	}
	if (gdr_attachment_pose_shader_version.is_valid()) {
		gdr_attachment_pose_shader.version_free(gdr_attachment_pose_shader_version);
	}
	if (gdr_attachment_pose_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_attachment_pose_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_attachment_pose_uniform_set);
	}
	if (gdr_attachment_pose_pipeline.is_valid()) {
		RD::get_singleton()->free_rid(gdr_attachment_pose_pipeline);
	}
	if (gdr_anim_attachment_time_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_anim_attachment_time_buffer);
	}
	RID gdr_anim_buffers[] = {
		gdr_anim_instance_info_buffer,
		gdr_anim_setup_int_buffer,
		gdr_anim_setup_float_buffer,
		gdr_anim_clip_info_buffer,
		gdr_anim_clip_header_buffer,
		gdr_anim_clip_key_buffer,
		gdr_anim_batch_item_buffer,
		gdr_vat_clip_info_buffer,
		gdr_vat_texel_buffer,
	};
	for (RID &buffer : gdr_anim_buffers) {
		if (buffer.is_valid()) {
			RD::get_singleton()->free_rid(buffer);
		}
	}

	if (skeleton_global_buffer.is_valid()) {
		RD::get_singleton()->free_rid(skeleton_global_buffer);
	}
	if (skeleton_atlas_buffer.is_valid()) {
		RD::get_singleton()->free_rid(skeleton_atlas_buffer);
	}

	RD::get_singleton()->free_rid(default_rd_storage_buffer);

	singleton = nullptr;
}

// Take a slot of exactly p_float_count floats, reusing a reclaimed one when the size
// matches. Returns the float offset into the atlas.
//
// ⚠ Callers depend on every offset staying 4-float aligned, because `atlas_offset` is
// stored in vec4 units. That holds for free: a slot is `bones * 12` (3D) or
// `bones * 8` (2D) floats, both multiples of 4, so the bump allocator never leaves an
// unaligned high-water mark and a reused slot inherits an aligned one.
uint32_t MeshStorage::_skeleton_atlas_alloc(uint32_t p_float_count) {
	LocalVector<uint32_t> *slots = skeleton_atlas_free_slots.getptr(p_float_count);
	if (slots != nullptr && !slots->is_empty()) {
		uint32_t offset = (*slots)[slots->size() - 1];
		slots->resize(slots->size() - 1);
		return offset;
	}

	uint32_t offset = skeleton_atlas_used;
	skeleton_atlas_used += p_float_count;
	_skeleton_atlas_ensure_capacity(skeleton_atlas_used);
	return offset;
}

// Hand a skeleton's atlas slot back. Without this the atlas was a pure bump allocator:
// `skeleton_free()` routes through `skeleton_allocate_data(rid, 0)`, which sets
// `size = 0` and skipped the allocation block entirely, so a dead skeleton's slot was
// never returned and neither was that of a live skeleton that changed bone count.
// Since the atlas grows by doubling and reallocates the GPU buffer each time, a scene
// that spawns and despawns skeletons -- a pooled-enemy or streaming setup, which is
// exactly what CommonGrounds is -- grew GPU memory without bound until allocation
// failed. It bites wherever the skeleton atlas is enabled, and most on WebGPU,
// where memory is tightest. See ledger RL-011.
void MeshStorage::_skeleton_atlas_release(Skeleton *p_skeleton) {
	if (!use_skeleton_atlas || p_skeleton->atlas_alloc_size == 0) {
		return;
	}
	uint32_t offset = p_skeleton->atlas_offset * 4;
	if (offset + p_skeleton->atlas_alloc_size == skeleton_atlas_used) {
		// Last slot out: give it straight back to the bump allocator so a
		// spawn/despawn cycle at the tail does not grow the high-water mark.
		skeleton_atlas_used -= p_skeleton->atlas_alloc_size;
	} else {
		skeleton_atlas_free_slots[p_skeleton->atlas_alloc_size].push_back(offset);
	}
	p_skeleton->atlas_offset = 0;
	p_skeleton->atlas_alloc_size = 0;
}

void MeshStorage::_skeleton_atlas_upload(uint32_t p_offset_bytes, uint32_t p_size_bytes, const float *p_data) {
	if (p_size_bytes == 0) {
		return;
	}
	if (RD::get_singleton()->supports_buffer_direct_write()) {
		RD::get_singleton()->buffer_update_direct(skeleton_atlas_buffer, p_offset_bytes, p_size_bytes, p_data);
	} else {
		// Drivers without a direct queue write (Vulkan) use the regular staging path.
		RD::get_singleton()->buffer_update(skeleton_atlas_buffer, p_offset_bytes, p_size_bytes, p_data);
	}
}

/**
 * Grows the shared skeleton atlas and its GPU global-pose mirror.
 *
 * Purpose: Keeps atlas storage geometry for all skeletons in one power-of-two
 * buffer and re-uploads the authoritative CPU mirror after replacement.
 * Parameters: p_floats_needed - minimum float capacity required.
 * Returns: Nothing.
 * Side effects: Frees/recreates skeleton_atlas_buffer and skeleton_global_buffer,
 * copies existing GPU global poses into the new mirror, bumps atlas generation
 * and invalidates cached uniform sets.
 * Thread safety: Render-thread only.
 * Performance: O(live atlas floats) only on rare growth events.
 * Limitations: Global-pose mirror is GPU-only; previous values are preserved
 * by buffer_copy rather than a CPU mirror.
 */
void MeshStorage::_skeleton_atlas_ensure_capacity(uint32_t p_floats_needed) {
	if (p_floats_needed <= skeleton_atlas_capacity) {
		return;
	}
	// Grow to next power of two, minimum 64KB worth of floats.
	uint32_t new_capacity = MAX(skeleton_atlas_capacity * 2, (uint32_t)(64 * 1024 / sizeof(float)));
	while (new_capacity < p_floats_needed) {
		new_capacity *= 2;
	}

	const uint32_t live_floats = MIN(skeleton_atlas_used, skeleton_atlas_capacity);

	// Preserve GPU-computed global poses for skeletons that may not be
	// re-evaluated immediately after an atlas resize (for example LOD-skipped
	// or temporarily static GPU-animated rigs).
	const RID old_global_buffer = skeleton_global_buffer;
	RID new_global_buffer = RD::get_singleton()->storage_buffer_create(new_capacity * sizeof(float));
	if (old_global_buffer.is_valid() && live_floats > 0) {
		RD::get_singleton()->buffer_copy(old_global_buffer, new_global_buffer, 0, 0, live_floats * sizeof(float));
	}
	if (old_global_buffer.is_valid()) {
		RD::get_singleton()->free_rid(old_global_buffer);
	}
	skeleton_global_buffer = new_global_buffer;
	gdr_animation_uniform_set = RID(); // Animation shader binds both buffers.

	if (skeleton_atlas_buffer.is_valid()) {
		RD::get_singleton()->free_rid(skeleton_atlas_buffer);
	}
	skeleton_atlas_buffer_generation++;
	skeleton_atlas_buffer = RD::get_singleton()->storage_buffer_create(new_capacity * sizeof(float));
	gdr_animation_uniform_set = RID(); // Animation shader binds the atlas buffer RID.
	skeleton_atlas_capacity = new_capacity;
	skeleton_atlas_data.resize(new_capacity);
	skeleton_atlas_uniform_set = RID(); // Invalidate.
	skeleton_atlas_uniform_set_3d = RID(); // Invalidate draw-time set too.
	_skeleton_atlas_rebuild_uniform_set(); // Rebuild immediately so it's always available.

	// ⚠ The new buffer is uninitialized, and `_update_dirty_skeletons` only uploads the
	// range covering skeletons dirty *this frame*. Without this re-upload, every
	// skeleton that is not dirty on the frame the atlas grows points at garbage GPU
	// memory until it next becomes dirty. Animating skeletons are dirty every frame and
	// hide it; a skeleton posed once and left static -- a ragdoll at rest, a posed prop
	// -- renders with undefined bone transforms the moment some *other* skeleton
	// triggers a grow. The CPU mirror survives the resize (LocalVector preserves
	// contents), so it is the authority here. See ledger RL-012.
	if (live_floats > 0) {
		_skeleton_atlas_upload(0, live_floats * sizeof(float), skeleton_atlas_data.ptr());
	}
}

void MeshStorage::_skeleton_atlas_rebuild_uniform_set() {
	if (skeleton_atlas_uniform_set.is_valid()) {
		return; // Still valid.
	}
	if (!skeleton_atlas_buffer.is_valid()) {
		return;
	}
	Vector<RD::Uniform> uniforms;
	{
		RD::Uniform u;
		u.binding = 0;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(skeleton_atlas_buffer);
		uniforms.push_back(u);
	}
	skeleton_atlas_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[0], SkeletonShader::UNIFORM_SET_SKELETON);
}

bool MeshStorage::free(RID p_rid) {
	if (owns_mesh(p_rid)) {
		mesh_free(p_rid);
		return true;
	} else if (owns_mesh_instance(p_rid)) {
		mesh_instance_free(p_rid);
		return true;
	} else if (owns_multimesh(p_rid)) {
		multimesh_free(p_rid);
		return true;
	} else if (owns_skeleton(p_rid)) {
		skeleton_free(p_rid);
		return true;
	} else if (gdr_vat_asset_owner.owns(p_rid)) {
		gdr_vat_asset_owner.free(p_rid);
		return true;
	} else if (gdr_anim_instance_owner.owns(p_rid)) {
		gdr_anim_instance_owner.free(p_rid);
		return true;
	} else if (gdr_anim_clip_owner.owns(p_rid)) {
		GdrAnimClip *clip = gdr_anim_clip_owner.get_or_null(p_rid);
		if (clip != nullptr) {
			if (clip->info_index < gdr_anim_clip_infos.size()) {
				gdr_anim_clip_infos[clip->info_index].track_count = 0;
			}
			gdr_anim_clip_free_indices.push_back(clip->info_index);
		}
		gdr_anim_clip_owner.free(p_rid);
		gdr_anim_clip_buffers_dirty = true;
		return true;
	}

	return false;
}

/* MESH API */

RID MeshStorage::mesh_allocate() {
	return mesh_owner.allocate_rid();
}

void MeshStorage::mesh_initialize(RID p_rid) {
	mesh_owner.initialize_rid(p_rid, Mesh());
}

void MeshStorage::mesh_free(RID p_rid) {
	mesh_clear(p_rid);
	mesh_set_shadow_mesh(p_rid, RID());
	Mesh *mesh = mesh_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(mesh);

	mesh->dependency.deleted_notify(p_rid);
	if (mesh->instances.size()) {
		ERR_PRINT("deleting mesh with active instances");
	}
	if (mesh->shadow_owners.size()) {
		for (Mesh *E : mesh->shadow_owners) {
			Mesh *shadow_owner = E;
			shadow_owner->shadow_mesh = RID();
			shadow_owner->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
		}
	}
	mesh_owner.free(p_rid);
}

void MeshStorage::mesh_set_blend_shape_count(RID p_mesh, int p_blend_shape_count) {
	ERR_FAIL_COND(p_blend_shape_count < 0);

	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	ERR_FAIL_COND(mesh->surface_count > 0); //surfaces already exist

	mesh->blend_shape_count = p_blend_shape_count;
}

/// Returns stride
void MeshStorage::mesh_add_surface(RID p_mesh, const RenderingServerTypes::SurfaceData &p_surface) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	ERR_FAIL_COND(mesh->surface_count == RSE::MAX_MESH_SURFACES);

#ifdef DEBUG_ENABLED
	//do a validation, to catch errors first
	{
		uint32_t stride = 0;
		uint32_t attrib_stride = 0;
		uint32_t skin_stride = 0;

		for (int i = 0; i < RSE::ARRAY_WEIGHTS; i++) {
			if ((p_surface.format & (1ULL << i))) {
				switch (i) {
					case RSE::ARRAY_VERTEX: {
						if ((p_surface.format & RSE::ARRAY_FLAG_USE_2D_VERTICES) || (p_surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
							stride += sizeof(float) * 2;
						} else {
							stride += sizeof(float) * 3;
						}

					} break;
					case RSE::ARRAY_NORMAL: {
						stride += sizeof(uint16_t) * 2;

					} break;
					case RSE::ARRAY_TANGENT: {
						if (!(p_surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
							stride += sizeof(uint16_t) * 2;
						}
					} break;
					case RSE::ARRAY_COLOR: {
						attrib_stride += sizeof(uint32_t);
					} break;
					case RSE::ARRAY_TEX_UV: {
						if (p_surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
							attrib_stride += sizeof(uint16_t) * 2;
						} else {
							attrib_stride += sizeof(float) * 2;
						}

					} break;
					case RSE::ARRAY_TEX_UV2: {
						if (p_surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
							attrib_stride += sizeof(uint16_t) * 2;
						} else {
							attrib_stride += sizeof(float) * 2;
						}

					} break;
					case RSE::ARRAY_CUSTOM0:
					case RSE::ARRAY_CUSTOM1:
					case RSE::ARRAY_CUSTOM2:
					case RSE::ARRAY_CUSTOM3: {
						int idx = i - RSE::ARRAY_CUSTOM0;
						const uint32_t fmt_shift[RSE::ARRAY_CUSTOM_COUNT] = { RSE::ARRAY_FORMAT_CUSTOM0_SHIFT, RSE::ARRAY_FORMAT_CUSTOM1_SHIFT, RSE::ARRAY_FORMAT_CUSTOM2_SHIFT, RSE::ARRAY_FORMAT_CUSTOM3_SHIFT };
						uint32_t fmt = (p_surface.format >> fmt_shift[idx]) & RSE::ARRAY_FORMAT_CUSTOM_MASK;
						const uint32_t fmtsize[RSE::ARRAY_CUSTOM_MAX] = { 4, 4, 4, 8, 4, 8, 12, 16 };
						attrib_stride += fmtsize[fmt];

					} break;
					case RSE::ARRAY_WEIGHTS:
					case RSE::ARRAY_BONES: {
						//uses a separate array
						bool use_8 = p_surface.format & RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS;
						skin_stride += sizeof(int16_t) * (use_8 ? 16 : 8);
					} break;
				}
			}
		}

		int expected_size = stride * p_surface.vertex_count;
		ERR_FAIL_COND_MSG(expected_size != p_surface.vertex_data.size(), "Size of vertex data provided (" + itos(p_surface.vertex_data.size()) + ") does not match expected (" + itos(expected_size) + ")");

		int bs_expected_size = expected_size * mesh->blend_shape_count;

		ERR_FAIL_COND_MSG(bs_expected_size != p_surface.blend_shape_data.size(), "Size of blend shape data provided (" + itos(p_surface.blend_shape_data.size()) + ") does not match expected (" + itos(bs_expected_size) + ")");

		int expected_attrib_size = attrib_stride * p_surface.vertex_count;
		ERR_FAIL_COND_MSG(expected_attrib_size != p_surface.attribute_data.size(), "Size of attribute data provided (" + itos(p_surface.attribute_data.size()) + ") does not match expected (" + itos(expected_attrib_size) + ")");

		if ((p_surface.format & RSE::ARRAY_FORMAT_WEIGHTS) && (p_surface.format & RSE::ARRAY_FORMAT_BONES)) {
			expected_size = skin_stride * p_surface.vertex_count;
			ERR_FAIL_COND_MSG(expected_size != p_surface.skin_data.size(), "Size of skin data provided (" + itos(p_surface.skin_data.size()) + ") does not match expected (" + itos(expected_size) + ")");
		}
	}

#endif

	uint64_t surface_version = p_surface.format & (uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
	RenderingServerTypes::SurfaceData new_surface = p_surface;
#ifdef DISABLE_DEPRECATED

	ERR_FAIL_COND_MSG(surface_version != RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION, "Surface version provided (" + itos(int(surface_version >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT)) + ") does not match current version (" + itos(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) + ")");

#else

	if (surface_version != uint64_t(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION)) {
		RS::get_singleton()->fix_surface_compatibility(new_surface);
		surface_version = new_surface.format & (RSE::ARRAY_FLAG_FORMAT_VERSION_MASK << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
		ERR_FAIL_COND_MSG(surface_version != RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION,
				vformat("Surface version provided (%d) does not match current version (%d).",
						(surface_version >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) & RSE::ARRAY_FLAG_FORMAT_VERSION_MASK,
						(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) & RSE::ARRAY_FLAG_FORMAT_VERSION_MASK));
	}
#endif

	Mesh::Surface *s = memnew(Mesh::Surface);
	s->cache_generation = s_surface_cache_generation.fetch_add(1, std::memory_order_relaxed);

	s->format = new_surface.format;
	s->primitive = new_surface.primitive;

	const bool use_as_storage = (new_surface.skin_data.size() || mesh->blend_shape_count > 0);
	const bool requested_storage_buffer = (new_surface.format & RSE::ARRAY_FLAG_USE_STORAGE_BUFFER);
	const BitField<RD::BufferCreationBits> as_storage_flag = (use_as_storage || requested_storage_buffer) ? RD::BUFFER_CREATION_AS_STORAGE_BIT : 0;
	const BitField<RD::BufferCreationBits> requested_storage_flag = requested_storage_buffer ? RD::BUFFER_CREATION_AS_STORAGE_BIT : 0;

	if (new_surface.vertex_data.size()) {
		// If we have an uncompressed surface that contains normals, but not tangents, we need to differentiate the array
		// from a compressed array in the shader. To do so, we allow the normal to read 4 components out of the buffer
		// But only give it 2 components per normal. So essentially, each vertex reads the next normal in normal.zw.
		// This allows us to avoid adding a shader permutation, and avoid passing dummy tangents. Since the stride is kept small
		// this should still be a net win for bandwidth.
		// If we do this, then the last normal will read past the end of the array. So we need to pad the array with dummy data.
		if (!(new_surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) && (new_surface.format & RSE::ARRAY_FORMAT_NORMAL) && !(new_surface.format & RSE::ARRAY_FORMAT_TANGENT)) {
			// Unfortunately, we need to copy the buffer, which is fine as doing a resize triggers a CoW anyway.
			Vector<uint8_t> new_vertex_data;
			new_vertex_data.resize_initialized(new_surface.vertex_data.size() + sizeof(uint16_t) * 2);
			memcpy(new_vertex_data.ptrw(), new_surface.vertex_data.ptr(), new_surface.vertex_data.size());
			s->vertex_buffer = RD::get_singleton()->vertex_buffer_create(new_vertex_data.size(), new_vertex_data, as_storage_flag);
			s->vertex_buffer_size = new_vertex_data.size();
		} else {
			s->vertex_buffer = RD::get_singleton()->vertex_buffer_create(new_surface.vertex_data.size(), new_surface.vertex_data, as_storage_flag);
			s->vertex_buffer_size = new_surface.vertex_data.size();
		}
	}

	if (new_surface.attribute_data.size()) {
		s->attribute_buffer = RD::get_singleton()->vertex_buffer_create(new_surface.attribute_data.size(), new_surface.attribute_data, requested_storage_flag);
		s->attribute_buffer_size = new_surface.attribute_data.size();
	}
	if (new_surface.skin_data.size()) {
		s->skin_buffer = RD::get_singleton()->vertex_buffer_create(new_surface.skin_data.size(), new_surface.skin_data, as_storage_flag);
		s->skin_buffer_size = new_surface.skin_data.size();
	}

	s->vertex_count = new_surface.vertex_count;
	if (s->vertex_count > 0) {
		// Interleaved M4 pool slice: vertex_count * per-vertex stride rounded down to the
		// 4-byte vertex layout units (drops the +4 trailing pad of the source buffer).
		const uint32_t vertex_stride_bytes = ((s->vertex_buffer_size / s->vertex_count) / 4) * 4;
		s->batch_slice_bytes = s->vertex_count * vertex_stride_bytes;
	}
	if (new_surface.attribute_data.is_empty()) {
		s->batch_shared_vao_eligible = true;
	} else if (s->batch_slice_bytes > 0 && new_surface.attribute_data.size() <= s->batch_slice_bytes && (s->format & RSE::ARRAY_FORMAT_BONES)) {
		// Keep a CPU copy only for skinned surfaces eligible for the shared-VAO
		// batched draw path, so the per-slot attribute replicates can be rebuilt
		// when the skinning pool grows.
		s->attribute_data = new_surface.attribute_data;
		s->batch_shared_vao_eligible = true;
	} else {
		s->batch_shared_vao_eligible = false;
	}

	if (new_surface.format & RSE::ARRAY_FORMAT_BONES) {
		mesh->has_bone_weights = true;
	}

	if (new_surface.index_count) {
		bool is_index_16 = new_surface.vertex_count <= 65536 && new_surface.vertex_count > 0;

		s->index_buffer = RD::get_singleton()->index_buffer_create(new_surface.index_count, is_index_16 ? RD::INDEX_BUFFER_FORMAT_UINT16 : RD::INDEX_BUFFER_FORMAT_UINT32, new_surface.index_data, false, requested_storage_flag);
		s->index_buffer_size = new_surface.index_data.size();
		s->index_count = new_surface.index_count;
		s->index_array = RD::get_singleton()->index_array_create(s->index_buffer, 0, s->index_count);
		if (new_surface.lods.size()) {
			s->lods = memnew_arr(Mesh::Surface::LOD, new_surface.lods.size());
			s->lod_count = new_surface.lods.size();

			for (int i = 0; i < new_surface.lods.size(); i++) {
				uint32_t indices = new_surface.lods[i].index_data.size() / (is_index_16 ? 2 : 4);
				s->lods[i].index_buffer = RD::get_singleton()->index_buffer_create(indices, is_index_16 ? RD::INDEX_BUFFER_FORMAT_UINT16 : RD::INDEX_BUFFER_FORMAT_UINT32, new_surface.lods[i].index_data);
				s->lods[i].index_buffer_size = new_surface.lods[i].index_data.size();
				s->lods[i].index_array = RD::get_singleton()->index_array_create(s->lods[i].index_buffer, 0, indices);
				s->lods[i].edge_length = new_surface.lods[i].edge_length;
				s->lods[i].index_count = indices;
			}

			// GPU LOD: concatenate the base LOD and every generated LOD into one
			// index buffer so one indirect command can select any level by
			// writing first_index/index_count. Only generated when levels fit the
			// fixed GPU LOD profile; otherwise the CPU LOD path is used.
			if (new_surface.lods.size() + 1u <= GDR::LOD_PROFILE_MAX_LEVELS) {
				const uint32_t elem_bytes = is_index_16 ? 2u : 4u;
				uint32_t total_indices = new_surface.index_count;
				for (int i = 0; i < new_surface.lods.size(); i++) {
					total_indices += s->lods[i].index_count;
				}
				Vector<uint8_t> combined;
				combined.resize((int)(total_indices * elem_bytes));
				uint8_t *dst = combined.ptrw();
				uint32_t written = 0;
				if (!new_surface.index_data.is_empty()) {
					memcpy(dst, new_surface.index_data.ptr(), new_surface.index_data.size());
					written += new_surface.index_data.size();
				}
				for (int i = 0; i < new_surface.lods.size(); i++) {
					const Vector<uint8_t> &lod_data = new_surface.lods[i].index_data;
					if (!lod_data.is_empty()) {
						memcpy(dst + written, lod_data.ptr(), lod_data.size());
						written += lod_data.size();
					}
				}
				if (written == combined.size()) {
					s->combined_index_buffer = RD::get_singleton()->index_buffer_create(total_indices, is_index_16 ? RD::INDEX_BUFFER_FORMAT_UINT16 : RD::INDEX_BUFFER_FORMAT_UINT32, combined, false, requested_storage_flag);
					s->combined_index_array = RD::get_singleton()->index_array_create(s->combined_index_buffer, 0, total_indices);
					s->combined_index_count = total_indices;
				}
			}
		}
	}

	ERR_FAIL_COND_MSG(!new_surface.index_count && !new_surface.vertex_count, "Meshes must contain a vertex array, an index array, or both");

	s->aabb = new_surface.aabb;
	s->bone_aabbs = new_surface.bone_aabbs; //only really useful for returning them.
	s->mesh_to_skeleton_xform = p_surface.mesh_to_skeleton_xform;
	{
		// Precompute skeleton-space bone AABBs + cached inverse (see header).
		// The (-1,-1,-1) "unused bone" sentinel must be preserved verbatim.
		s->bone_aabbs_skeleton_space.resize(s->bone_aabbs.size());
		s->active_bone_indices.clear();
		s->active_bone_aabbs_skeleton_space.clear();
		for (int i = 0; i < s->bone_aabbs.size(); i++) {
			const AABB &baabb = s->bone_aabbs[i];
			const AABB sk_baabb = (baabb.size == Vector3(-1, -1, -1)) ? baabb : s->mesh_to_skeleton_xform.xform(baabb);
			s->bone_aabbs_skeleton_space.write[i] = sk_baabb;
			if (baabb.size != Vector3(-1, -1, -1)) {
				s->active_bone_indices.push_back(i);
				s->active_bone_aabbs_skeleton_space.push_back(sk_baabb);
			}
		}
		s->skeleton_to_mesh_xform = s->mesh_to_skeleton_xform.affine_inverse();
	}

	s->uv_scale = new_surface.uv_scale;

	if (mesh->blend_shape_count > 0) {
		s->blend_shape_buffer = RD::get_singleton()->storage_buffer_create(new_surface.blend_shape_data.size(), new_surface.blend_shape_data);
		s->blend_shape_buffer_size = new_surface.blend_shape_data.size();
	}

	if (use_as_storage) {
		Vector<RD::Uniform> uniforms;
		{
			RD::Uniform u;
			u.binding = 0;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			if (s->vertex_buffer.is_valid()) {
				u.append_id(s->vertex_buffer);
			} else {
				u.append_id(default_rd_storage_buffer);
			}
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 1;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			if (s->skin_buffer.is_valid()) {
				u.append_id(s->skin_buffer);
			} else {
				u.append_id(default_rd_storage_buffer);
			}
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 2;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			if (s->blend_shape_buffer.is_valid()) {
				u.append_id(s->blend_shape_buffer);
			} else {
				u.append_id(default_rd_storage_buffer);
			}
			uniforms.push_back(u);
		}

		s->uniform_set = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[0], SkeletonShader::UNIFORM_SET_SURFACE);
	}

	if (mesh->surface_count == 0) {
		mesh->aabb = new_surface.aabb;
	} else {
		mesh->aabb.merge_with(new_surface.aabb);
	}
	mesh->skeleton_aabb_version = 0;

	s->material = new_surface.material;

	mesh->surfaces = (Mesh::Surface **)memrealloc(mesh->surfaces, sizeof(Mesh::Surface *) * (mesh->surface_count + 1));
	mesh->surfaces[mesh->surface_count] = s;
	mesh->surface_count++;
	mesh->gpu_aabb_version++;

	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_add_surface(mi, mesh, mesh->surface_count - 1);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);

	for (Mesh *E : mesh->shadow_owners) {
		Mesh *shadow_owner = E;
		shadow_owner->shadow_mesh = RID();
		shadow_owner->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
	}

	mesh->material_cache.clear();
}

void MeshStorage::_mesh_surface_clear(Mesh *p_mesh, int p_surface) {
	Mesh::Surface &s = *p_mesh->surfaces[p_surface];
	p_mesh->gpu_aabb_version++;

	if (s.vertex_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.vertex_buffer); // Clears arrays as dependency automatically, including all versions.
	}
	if (s.attribute_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.attribute_buffer);
	}
	if (s.skin_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.skin_buffer);
	}
	if (s.versions) {
		memfree(s.versions); // reallocs, so free with memfree.
	}

	if (s.index_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.index_buffer);
	}
	if (s.combined_index_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.combined_index_buffer);
	}

	if (s.lod_count) {
		for (uint32_t j = 0; j < s.lod_count; j++) {
			RD::get_singleton()->free_rid(s.lods[j].index_buffer);
		}
		memdelete_arr(s.lods);
	}

	if (s.blend_shape_buffer.is_valid()) {
		RD::get_singleton()->free_rid(s.blend_shape_buffer);
	}

	_skinning_pool_free_buffers(&s);

	memdelete(p_mesh->surfaces[p_surface]);
}

int MeshStorage::mesh_get_blend_shape_count(RID p_mesh) const {
	const Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, -1);
	return mesh->blend_shape_count;
}

void MeshStorage::mesh_set_blend_shape_mode(RID p_mesh, RSE::BlendShapeMode p_mode) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_INDEX((int)p_mode, 2);

	mesh->blend_shape_mode = p_mode;
}

RSE::BlendShapeMode MeshStorage::mesh_get_blend_shape_mode(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RSE::BLEND_SHAPE_MODE_NORMALIZED);
	return mesh->blend_shape_mode;
}

void MeshStorage::mesh_surface_update_vertex_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	ERR_FAIL_COND(p_data.is_empty());
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(mesh->surfaces[p_surface]->vertex_buffer.is_null());

	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();

	RD::get_singleton()->buffer_update(mesh->surfaces[p_surface]->vertex_buffer, p_offset, data_size, r);
}

void MeshStorage::mesh_surface_update_attribute_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	ERR_FAIL_COND(p_data.is_empty());
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(mesh->surfaces[p_surface]->attribute_buffer.is_null());

	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();

	RD::get_singleton()->buffer_update(mesh->surfaces[p_surface]->attribute_buffer, p_offset, data_size, r);
}

void MeshStorage::mesh_surface_update_skin_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	ERR_FAIL_COND(p_data.is_empty());
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(mesh->surfaces[p_surface]->skin_buffer.is_null());

	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();

	RD::get_singleton()->buffer_update(mesh->surfaces[p_surface]->skin_buffer, p_offset, data_size, r);
}

void RendererRD::MeshStorage::mesh_surface_update_index_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	ERR_FAIL_COND(p_data.is_empty());
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(mesh->surfaces[p_surface]->index_buffer.is_null());

	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();

	RD::get_singleton()->buffer_update(mesh->surfaces[p_surface]->index_buffer, p_offset, data_size, r);
}

RID MeshStorage::mesh_surface_get_vertex_buffer_rd_rid(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());
	return mesh->surfaces[p_surface]->vertex_buffer;
}

RID MeshStorage::mesh_surface_get_attribute_buffer_rd_rid(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());
	return mesh->surfaces[p_surface]->attribute_buffer;
}

RID MeshStorage::mesh_surface_get_skin_buffer_rd_rid(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());
	return mesh->surfaces[p_surface]->skin_buffer;
}

RID MeshStorage::mesh_surface_get_index_buffer_rd_rid(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());
	return mesh->surfaces[p_surface]->index_buffer;
}

void MeshStorage::mesh_surface_set_material(RID p_mesh, int p_surface, RID p_material) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	mesh->surfaces[p_surface]->material = p_material;

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
	mesh->material_cache.clear();
}

RID MeshStorage::mesh_surface_get_material(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());

	return mesh->surfaces[p_surface]->material;
}

RenderingServerTypes::SurfaceData MeshStorage::mesh_get_surface(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RenderingServerTypes::SurfaceData());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RenderingServerTypes::SurfaceData());

	Mesh::Surface &s = *mesh->surfaces[p_surface];

	RenderingServerTypes::SurfaceData sd;
	sd.format = s.format;
	if (s.vertex_buffer.is_valid()) {
		sd.vertex_data = RD::get_singleton()->buffer_get_data(s.vertex_buffer);
		// When using an uncompressed buffer with normals, but without tangents, we have to trim the padding.
		if (!(s.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) && (s.format & RSE::ARRAY_FORMAT_NORMAL) && !(s.format & RSE::ARRAY_FORMAT_TANGENT)) {
			sd.vertex_data.resize(sd.vertex_data.size() - sizeof(uint16_t) * 2);
		}
	}
	if (s.attribute_buffer.is_valid()) {
		sd.attribute_data = RD::get_singleton()->buffer_get_data(s.attribute_buffer);
	}
	if (s.skin_buffer.is_valid()) {
		sd.skin_data = RD::get_singleton()->buffer_get_data(s.skin_buffer);
	}
	sd.vertex_count = s.vertex_count;
	sd.index_count = s.index_count;
	sd.primitive = s.primitive;

	if (sd.index_count) {
		sd.index_data = RD::get_singleton()->buffer_get_data(s.index_buffer);
	}
	sd.aabb = s.aabb;
	sd.uv_scale = s.uv_scale;
	for (uint32_t i = 0; i < s.lod_count; i++) {
		RenderingServerTypes::SurfaceData::LOD lod;
		lod.edge_length = s.lods[i].edge_length;
		lod.index_data = RD::get_singleton()->buffer_get_data(s.lods[i].index_buffer);
		sd.lods.push_back(lod);
	}

	sd.bone_aabbs = s.bone_aabbs;
	sd.mesh_to_skeleton_xform = s.mesh_to_skeleton_xform;

	if (s.blend_shape_buffer.is_valid()) {
		sd.blend_shape_data = RD::get_singleton()->buffer_get_data(s.blend_shape_buffer);
	}

	return sd;
}

int MeshStorage::mesh_get_surface_count(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, 0);
	return mesh->surface_count;
}

bool MeshStorage::mesh_surface_get_gpu_lod_profile(void *p_surface, uint32_t &r_level_count, float *r_edge_length, uint32_t *r_index_count, uint32_t *r_first_index) const {
	Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
	if (s == nullptr || !mesh_surface_has_gpu_lod(p_surface)) {
		return false;
	}
	const uint32_t levels = s->lod_count + 1u;
	if (levels > GDR::LOD_PROFILE_MAX_LEVELS) {
		return false;
	}
	r_level_count = levels;
	r_edge_length[0] = 0.0f;
	r_index_count[0] = s->index_count;
	r_first_index[0] = 0;
	uint32_t first = s->index_count;
	for (uint32_t i = 0; i < s->lod_count; i++) {
		r_edge_length[i + 1] = s->lods[i].edge_length;
		r_index_count[i + 1] = s->lods[i].index_count;
		r_first_index[i + 1] = first;
		first += s->lods[i].index_count;
	}
	return true;
}

void MeshStorage::mesh_set_custom_aabb(RID p_mesh, const AABB &p_aabb) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	mesh->custom_aabb = p_aabb;

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

AABB MeshStorage::mesh_get_custom_aabb(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, AABB());
	return mesh->custom_aabb;
}

static _FORCE_INLINE_ void _mesh_aabb_merge_inline(AABB &r_aabb, const AABB &p_aabb) {
	const Vector3 beg_1 = r_aabb.position;
	const Vector3 beg_2 = p_aabb.position;
	const Vector3 end_1 = r_aabb.size + beg_1;
	const Vector3 end_2 = p_aabb.size + beg_2;

	const Vector3 minv(
			(beg_1.x < beg_2.x) ? beg_1.x : beg_2.x,
			(beg_1.y < beg_2.y) ? beg_1.y : beg_2.y,
			(beg_1.z < beg_2.z) ? beg_1.z : beg_2.z);
	const Vector3 maxv(
			(end_1.x > end_2.x) ? end_1.x : end_2.x,
			(end_1.y > end_2.y) ? end_1.y : end_2.y,
			(end_1.z > end_2.z) ? end_1.z : end_2.z);

	r_aabb.position = minv;
	r_aabb.size = maxv - minv;
}

AABB MeshStorage::mesh_get_aabb(RID p_mesh, RID p_skeleton) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, AABB());

	if (mesh->custom_aabb != AABB()) {
		return mesh->custom_aabb;
	}

	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	// A mesh can be shared by multiple skeletons and we need to avoid using the AABB from a different skeleton.
	if (!skeleton || skeleton->size == 0 || (mesh->skeleton_aabb_version == skeleton->version && mesh->skeleton_aabb_rid == p_skeleton)) {
		return mesh->aabb;
	}

	AABB aabb;

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		AABB laabb;
		const Mesh::Surface &surface = *mesh->surfaces[i];
		if ((surface.format & RSE::ARRAY_FORMAT_BONES) && surface.bone_aabbs.size()) {
			int bs = surface.bone_aabbs.size();
			int sbs = skeleton->size;
			ERR_CONTINUE(bs > sbs);
			const float *baseptr = skeleton_data_ptr(skeleton);

			bool found_bone_aabb = false;
			if (!surface.active_bone_indices.is_empty()) {
				const int count = surface.active_bone_indices.size();
				const int *bone_indices = surface.active_bone_indices.ptr();
				const AABB *bone_aabbs = surface.active_bone_aabbs_skeleton_space.ptr();
				if (skeleton->use_2d) {
					for (int k = 0; k < count; k++) {
						const int j = bone_indices[k];
						const float *dataptr = baseptr + j * 8;
						const float b00 = dataptr[0], b01 = dataptr[1], tx = dataptr[3];
						const float b10 = dataptr[4], b11 = dataptr[5], ty = dataptr[7];
						const AABB &baabb = bone_aabbs[k];
						const float min_x = baabb.position.x, min_y = baabb.position.y, min_z = baabb.position.z;
						const float max_x = min_x + baabb.size.x, max_y = min_y + baabb.size.y, max_z = min_z + baabb.size.z;
						float tmin0 = tx, tmax0 = tx, tmin1 = ty, tmax1 = ty, tmin2 = 0.0f, tmax2 = 0.0f;
						{
							const float e = b00 * min_x, f = b00 * max_x;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = b01 * min_y, f = b01 * max_y;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = 0.0f * min_z, f = 0.0f * max_z;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = b10 * min_x, f = b10 * max_x;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = b11 * min_y, f = b11 * max_y;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = 0.0f * min_z, f = 0.0f * max_z;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						AABB xbaabb;
						xbaabb.position = Vector3(tmin0, tmin1, tmin2);
						xbaabb.size = Vector3(tmax0 - tmin0, tmax1 - tmin1, tmax2 - tmin2);
						if (found_bone_aabb) {
							_mesh_aabb_merge_inline(laabb, xbaabb);
						} else {
							laabb = xbaabb;
							found_bone_aabb = true;
						}
					}
				} else {
					for (int k = 0; k < count; k++) {
						const int j = bone_indices[k];
						const float *dataptr = baseptr + j * 12;
						const float r00 = dataptr[0], r01 = dataptr[1], r02 = dataptr[2], tx = dataptr[3];
						const float r10 = dataptr[4], r11 = dataptr[5], r12 = dataptr[6], ty = dataptr[7];
						const float r20 = dataptr[8], r21 = dataptr[9], r22 = dataptr[10], tz = dataptr[11];
						const AABB &baabb = bone_aabbs[k];
						const float min_x = baabb.position.x, min_y = baabb.position.y, min_z = baabb.position.z;
						const float max_x = min_x + baabb.size.x, max_y = min_y + baabb.size.y, max_z = min_z + baabb.size.z;
						float tmin0 = tx, tmax0 = tx, tmin1 = ty, tmax1 = ty, tmin2 = tz, tmax2 = tz;
						{
							const float e = r00 * min_x, f = r00 * max_x;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r01 * min_y, f = r01 * max_y;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r02 * min_z, f = r02 * max_z;
							tmin0 += e < f ? e : f;
							tmax0 += e < f ? f : e;
						}
						{
							const float e = r10 * min_x, f = r10 * max_x;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r11 * min_y, f = r11 * max_y;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r12 * min_z, f = r12 * max_z;
							tmin1 += e < f ? e : f;
							tmax1 += e < f ? f : e;
						}
						{
							const float e = r20 * min_x, f = r20 * max_x;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						{
							const float e = r21 * min_y, f = r21 * max_y;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						{
							const float e = r22 * min_z, f = r22 * max_z;
							tmin2 += e < f ? e : f;
							tmax2 += e < f ? f : e;
						}
						AABB xbaabb;
						xbaabb.position = Vector3(tmin0, tmin1, tmin2);
						xbaabb.size = Vector3(tmax0 - tmin0, tmax1 - tmin1, tmax2 - tmin2);
						if (found_bone_aabb) {
							_mesh_aabb_merge_inline(laabb, xbaabb);
						} else {
							laabb = xbaabb;
							found_bone_aabb = true;
						}
					}
				}
			} else {
				// Fallback for surfaces created before the compact active-bone cache existed.
				const AABB *skbones = surface.bone_aabbs.ptr();
				if (skeleton->use_2d) {
					for (int j = 0; j < bs; j++) {
						if (skbones[j].size == Vector3(-1, -1, -1)) {
							continue;
						}
						const float *dataptr = baseptr + j * 8;
						Transform3D mtx;
						mtx.basis.rows[0][0] = dataptr[0];
						mtx.basis.rows[0][1] = dataptr[1];
						mtx.origin.x = dataptr[3];
						mtx.basis.rows[1][0] = dataptr[4];
						mtx.basis.rows[1][1] = dataptr[5];
						mtx.origin.y = dataptr[7];
						AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
						baabb = mtx.xform(baabb);
						if (!found_bone_aabb) {
							laabb = baabb;
							found_bone_aabb = true;
						} else {
							laabb.merge_with(baabb);
						}
					}
				} else {
					for (int j = 0; j < bs; j++) {
						if (skbones[j].size == Vector3(-1, -1, -1)) {
							continue;
						}
						const float *dataptr = baseptr + j * 12;
						Transform3D mtx;
						mtx.basis.rows[0][0] = dataptr[0];
						mtx.basis.rows[0][1] = dataptr[1];
						mtx.basis.rows[0][2] = dataptr[2];
						mtx.origin.x = dataptr[3];
						mtx.basis.rows[1][0] = dataptr[4];
						mtx.basis.rows[1][1] = dataptr[5];
						mtx.basis.rows[1][2] = dataptr[6];
						mtx.origin.y = dataptr[7];
						mtx.basis.rows[2][0] = dataptr[8];
						mtx.basis.rows[2][1] = dataptr[9];
						mtx.basis.rows[2][2] = dataptr[10];
						mtx.origin.z = dataptr[11];
						AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
						baabb = mtx.xform(baabb);
						if (!found_bone_aabb) {
							laabb = baabb;
							found_bone_aabb = true;
						} else {
							laabb.merge_with(baabb);
						}
					}
				}
			}

			if (found_bone_aabb) {
				// Transform skeleton bounds back to mesh's space if any animated AABB applied.
				const bool use_precomputed_bone_aabbs = surface.bone_aabbs_skeleton_space.size() == bs;
				laabb = (use_precomputed_bone_aabbs ? surface.skeleton_to_mesh_xform : surface.mesh_to_skeleton_xform.affine_inverse()).xform(laabb);
			}

			if (laabb.size == Vector3()) {
				laabb = surface.aabb;
			}
		} else {
			laabb = surface.aabb;
		}

		if (i == 0) {
			aabb = laabb;
		} else {
			_mesh_aabb_merge_inline(aabb, laabb);
		}
	}

	mesh->aabb = aabb;

	mesh->skeleton_aabb_version = skeleton->version;
	mesh->skeleton_aabb_rid = p_skeleton;
	return aabb;
}

void MeshStorage::mesh_get_aabb_batch(const RendererMeshStorage::MeshAABBBatchRequest *p_requests, AABB *r_results, int p_count) {
	GodotProfileZone("MeshStorage::mesh_get_aabb_batch");
	if (p_count <= 0) {
		return;
	}

#ifdef THREADS_ENABLED
	if (ParallelExecution::is_enabled(ParallelExecution::MODULE_DIRTY_AABB) && p_count >= (int)ParallelExecution::MIN_BATCH_ITEMS) {
		ParallelMeshAABB::Batch &batch = mesh_aabb_batch_scratch;
		batch.clear();
		batch.items.resize(p_count);
		const uint64_t batch_stamp = ++mesh_aabb_batch_stamp_counter;

		for (int i = 0; i < p_count; i++) {
			const RendererMeshStorage::MeshAABBBatchRequest &request = p_requests[i];
			ParallelMeshAABB::WorkItem item;

			if (request.has_custom_aabb) {
				item.shortcut = true;
				item.shortcut_aabb = request.custom_aabb;
				batch.items[i] = item;
				continue;
			}

			Mesh *mesh = mesh_owner.get_or_null(request.mesh);
			if (mesh == nullptr) {
				// Preserve the serial error path/output for invalid RIDs.
				item.shortcut = true;
				item.shortcut_aabb = mesh_get_aabb(request.mesh, request.skeleton);
				batch.items[i] = item;
				continue;
			}

			if (mesh->custom_aabb != AABB()) {
				item.shortcut = true;
				item.shortcut_aabb = mesh->custom_aabb;
				batch.items[i] = item;
				continue;
			}

			Skeleton *skeleton = skeleton_owner.get_or_null(request.skeleton);
			if (!skeleton || skeleton->size == 0 || (mesh->skeleton_aabb_version == skeleton->version && mesh->skeleton_aabb_rid == request.skeleton)) {
				item.shortcut = true;
				item.shortcut_aabb = mesh->aabb;
				batch.items[i] = item;
				continue;
			}

			if (!_skeleton_has_data(skeleton)) {
				item.shortcut = true;
				item.shortcut_aabb = mesh_get_aabb(request.mesh, request.skeleton);
				batch.items[i] = item;
				continue;
			}

			item.shortcut = false;
			item.skeleton_size = skeleton->size;
			item.skeleton_use_2d = skeleton->use_2d;
			item.skeleton_data = skeleton_data_ptr(skeleton);

			uint32_t surface_offset = 0;
			if (mesh->aabb_batch_stamp == batch_stamp) {
				surface_offset = mesh->aabb_batch_surface_offset;
			} else {
				surface_offset = batch.surfaces.size();
				const uint32_t old_size = batch.surfaces.size();
				const uint32_t surface_count = mesh->surface_count;
				batch.surfaces.resize(old_size + surface_count);
				for (uint32_t s = 0; s < surface_count; s++) {
					const Mesh::Surface &src = *mesh->surfaces[s];
					ParallelMeshAABB::SurfaceData dst;
					dst.has_bone_aabbs = (src.format & RSE::ARRAY_FORMAT_BONES) && src.bone_aabbs.size() > 0;
					dst.bone_aabb_count = src.bone_aabbs.size();
					dst.compact_active = !src.active_bone_indices.is_empty();
					dst.active_bone_count = src.active_bone_indices.size();
					dst.active_bone_indices = src.active_bone_indices.ptr();
					dst.active_bone_aabbs_skeleton_space = src.active_bone_aabbs_skeleton_space.ptr();
					dst.bone_aabbs = src.bone_aabbs.ptr();
					dst.use_precomputed_bone_aabbs = (int)src.bone_aabbs_skeleton_space.size() == dst.bone_aabb_count;
					dst.bone_aabbs_skeleton_space = src.bone_aabbs_skeleton_space.ptr();
					dst.mesh_to_skeleton_xform = src.mesh_to_skeleton_xform;
					dst.skeleton_to_mesh_xform = src.skeleton_to_mesh_xform;
					dst.surface_aabb = src.aabb;
					batch.surfaces[old_size + s] = dst;
				}
				mesh->aabb_batch_stamp = batch_stamp;
				mesh->aabb_batch_surface_offset = surface_offset;
			}
			item.surface_offset = surface_offset;
			item.surface_count = mesh->surface_count;
			batch.items[i] = item;
		}

		ParallelMeshAABB::compute_batch(batch, r_results, true);
		return;
	}
#endif

	for (int i = 0; i < p_count; i++) {
		if (p_requests[i].has_custom_aabb) {
			r_results[i] = p_requests[i].custom_aabb;
		} else {
			r_results[i] = mesh_get_aabb(p_requests[i].mesh, p_requests[i].skeleton);
		}
	}
}

void MeshStorage::mesh_set_path(RID p_mesh, const String &p_path) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	mesh->path = p_path;
}

String MeshStorage::mesh_get_path(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, String());

	return mesh->path;
}

void MeshStorage::mesh_set_shadow_mesh(RID p_mesh, RID p_shadow_mesh) {
	ERR_FAIL_COND_MSG(p_mesh == p_shadow_mesh, "Cannot set a mesh as its own shadow mesh.");
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	Mesh *shadow_mesh = mesh_owner.get_or_null(mesh->shadow_mesh);
	if (shadow_mesh) {
		shadow_mesh->shadow_owners.erase(mesh);
	}
	mesh->shadow_mesh = p_shadow_mesh;

	shadow_mesh = mesh_owner.get_or_null(mesh->shadow_mesh);

	if (shadow_mesh) {
		shadow_mesh->shadow_owners.insert(mesh);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::mesh_clear(RID p_mesh) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	// Clear instance data before mesh data.
	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_clear(mi);
	}

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		_mesh_surface_clear(mesh, i);
	}
	if (mesh->surfaces) {
		memfree(mesh->surfaces);
	}

	mesh->surfaces = nullptr;
	mesh->surface_count = 0;
	mesh->gpu_aabb_version++;
	mesh->material_cache.clear();
	mesh->has_bone_weights = false;
	mesh->aabb = AABB();
	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);

	for (Mesh *E : mesh->shadow_owners) {
		Mesh *shadow_owner = E;
		shadow_owner->shadow_mesh = RID();
		shadow_owner->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
	}
}

void MeshStorage::mesh_surface_remove(RID p_mesh, int p_surface) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);

	// Clear instance data before mesh data.
	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_remove_surface(mi, p_surface);
	}

	_mesh_surface_clear(mesh, p_surface);

	if ((uint32_t)p_surface < mesh->surface_count - 1) {
		memmove(mesh->surfaces + p_surface, mesh->surfaces + p_surface + 1, sizeof(Mesh::Surface *) * (mesh->surface_count - (p_surface + 1)));
	}
	mesh->surfaces = (Mesh::Surface **)memrealloc(mesh->surfaces, sizeof(Mesh::Surface *) * (mesh->surface_count - 1));
	--mesh->surface_count;

	mesh->material_cache.clear();

	mesh->skeleton_aabb_version = 0;

	if (mesh->has_bone_weights) {
		mesh->has_bone_weights = false;
		for (uint32_t i = 0; i < mesh->surface_count; i++) {
			if (mesh->surfaces[i]->format & RSE::ARRAY_FORMAT_BONES) {
				mesh->has_bone_weights = true;
				break;
			}
		}
	}

	if (mesh->surface_count == 0) {
		mesh->aabb = AABB();
	} else {
		mesh->aabb = mesh->surfaces[0]->aabb;
		for (uint32_t i = 1; i < mesh->surface_count; i++) {
			mesh->aabb.merge_with(mesh->surfaces[i]->aabb);
		}
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);

	for (Mesh *E : mesh->shadow_owners) {
		Mesh *shadow_owner = E;
		shadow_owner->shadow_mesh = RID();
		shadow_owner->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
	}
}

void MeshStorage::mesh_debug_usage(List<RenderingServerTypes::MeshInfo> *r_info) {
	for (const RID &mesh_rid : mesh_owner.get_owned_list()) {
		Mesh *mesh = mesh_owner.get_or_null(mesh_rid);
		if (!mesh) {
			continue;
		}
		RenderingServerTypes::MeshInfo mesh_info;
		mesh_info.mesh = mesh_rid;
		mesh_info.path = mesh->path;

		for (uint32_t surface_index = 0; surface_index < mesh->surface_count; surface_index++) {
			MeshStorage::Mesh::Surface *surface = mesh->surfaces[surface_index];

			mesh_info.vertex_buffer_size += surface->vertex_buffer_size;
			mesh_info.attribute_buffer_size += surface->attribute_buffer_size;
			mesh_info.skin_buffer_size += surface->skin_buffer_size;
			mesh_info.index_buffer_size += surface->index_buffer_size;
			mesh_info.blend_shape_buffer_size += surface->blend_shape_buffer_size;
			mesh_info.vertex_count += surface->vertex_count;

			for (uint32_t lod_index = 0; lod_index < surface->lod_count; lod_index++) {
				mesh_info.lod_index_buffers_size += surface->lods[lod_index].index_buffer_size;
			}
		}

		r_info->push_back(mesh_info);
	}
}

bool MeshStorage::mesh_needs_instance(RID p_mesh, bool p_has_skeleton) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, false);

	return mesh->blend_shape_count > 0 || (mesh->has_bone_weights && p_has_skeleton);
}

Dependency *MeshStorage::mesh_get_dependency(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, nullptr);

	return &mesh->dependency;
}

/* MESH INSTANCE */

RID MeshStorage::mesh_instance_create(RID p_base) {
	Mesh *mesh = mesh_owner.get_or_null(p_base);
	ERR_FAIL_NULL_V(mesh, RID());

	RID rid = mesh_instance_owner.make_rid();
	MeshInstance *mi = mesh_instance_owner.get_or_null(rid);

	mi->mesh = mesh;

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		_mesh_instance_add_surface(mi, mesh, i);
	}

	mi->I = mesh->instances.push_back(mi);

	mi->dirty = true;

	return rid;
}

void MeshStorage::mesh_instance_free(RID p_rid) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_rid);
	_mesh_instance_clear(mi);
	mi->mesh->instances.erase(mi->I);
	mi->I = nullptr;

	mesh_instance_owner.free(p_rid);
}

void MeshStorage::mesh_instance_set_skeleton(RID p_mesh_instance, RID p_skeleton) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	if (mi->skeleton == p_skeleton) {
		return;
	}
	mi->skeleton = p_skeleton;
	mi->skeleton_version = 0;
	mi->dirty = true;
	for (uint32_t i = 0; i < mi->surfaces.size(); i++) {
		mi->surfaces[i].params_buffer_initialized = false;
	}
}

void MeshStorage::mesh_instance_set_blend_shape_weight(RID p_mesh_instance, int p_shape, float p_weight) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	ERR_FAIL_NULL(mi);
	ERR_FAIL_INDEX(p_shape, (int)mi->blend_weights.size());
	mi->blend_weights[p_shape] = p_weight;
	mi->weights_dirty = true;
	//will be eventually updated
}

void MeshStorage::_mesh_instance_clear(MeshInstance *mi) {
	while (mi->surfaces.size()) {
		_mesh_instance_remove_surface(mi, mi->surfaces.size() - 1);
	}
	mi->dirty = false;
}

void MeshStorage::_mesh_instance_add_surface(MeshInstance *mi, Mesh *mesh, uint32_t p_surface) {
	if (mesh->blend_shape_count > 0 && mi->blend_weights_buffer.is_null()) {
		mi->blend_weights.resize(mesh->blend_shape_count);
		for (float &weight : mi->blend_weights) {
			weight = 0;
		}
		mi->blend_weights_buffer = RD::get_singleton()->storage_buffer_create(sizeof(float) * mi->blend_weights.size(), mi->blend_weights.span().reinterpret<uint8_t>());
		mi->weights_dirty = true;
	}

	MeshInstance::Surface s;
	if ((mesh->blend_shape_count > 0 || (mesh->surfaces[p_surface]->format & RSE::ARRAY_FORMAT_BONES)) && mesh->surfaces[p_surface]->vertex_buffer_size > 0) {
		if (_skinning_pool_surface_eligible(mesh, mesh->surfaces[p_surface])) {
			s.batch_slot = _skinning_pool_alloc_slot(mesh, p_surface, mesh->surfaces[p_surface]);
		} else {
			_mesh_instance_add_surface_buffer(mi, mesh, &s, p_surface, 0);
		}
	}

	mi->surfaces.push_back(s);
	mi->dirty = true;
}

void MeshStorage::_mesh_instance_add_surface_buffer(MeshInstance *mi, Mesh *mesh, MeshInstance::Surface *s, uint32_t p_surface, uint32_t p_buffer_index) {
	s->vertex_buffer[p_buffer_index] = RD::get_singleton()->vertex_buffer_create(mesh->surfaces[p_surface]->vertex_buffer_size, Vector<uint8_t>(), RD::BUFFER_CREATION_AS_STORAGE_BIT);
	if (s->params_buffer.is_null()) {
		s->params_buffer = RD::get_singleton()->storage_buffer_create(sizeof(SkeletonShader::PushConstant));
	}

	Vector<RD::Uniform> uniforms;
	{
		RD::Uniform u;
		u.binding = 1;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(s->vertex_buffer[p_buffer_index]);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 2;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		if (mi->blend_weights_buffer.is_valid()) {
			u.append_id(mi->blend_weights_buffer);
		} else {
			u.append_id(default_rd_storage_buffer);
		}
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 3;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(s->params_buffer);
		uniforms.push_back(u);
	}
	s->uniform_set[p_buffer_index] = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[0], SkeletonShader::UNIFORM_SET_INSTANCE);
}

/* M4 batched compute skinning pool helpers (skeleton-atlas fast path) */

bool MeshStorage::_skinning_pool_surface_eligible(const Mesh *p_mesh, const Mesh::Surface *p_surface) const {
	if (!use_skeleton_atlas || p_mesh->blend_shape_count > 0) {
		return false;
	}
	if (p_surface->vertex_count == 0 || p_surface->vertex_buffer_size == 0) {
		return false;
	}
	if (!(p_surface->format & RSE::ARRAY_FORMAT_BONES) || (p_surface->format & RSE::ARRAY_FLAG_USE_2D_VERTICES)) {
		return false;
	}
	if (p_surface->skin_buffer.is_null() || p_surface->uniform_set.is_null()) {
		return false;
	}
	return true;
}

void MeshStorage::_mesh_instance_release_cached_versions(Mesh::Surface *p_mesh_surface, MeshInstance::Surface *p_mi_surface) {
	if (p_mi_surface->versions == nullptr) {
		return;
	}
	p_mesh_surface->version_lock.lock();
	if (p_mi_surface->versions != nullptr) {
		for (uint32_t j = 0; j < p_mi_surface->version_count; j++) {
			RD::get_singleton()->free_rid(p_mi_surface->versions[j].vertex_array);
		}
		memfree(p_mi_surface->versions);
		p_mi_surface->versions = nullptr;
		p_mi_surface->version_count = 0;
		// Invalidate resolved draw state that may reference the freed arrays.
		p_mesh_surface->cache_generation = s_surface_cache_generation.fetch_add(1, std::memory_order_relaxed);
	}
	p_mesh_surface->version_lock.unlock();
}

void MeshStorage::_skinning_pool_rebuild_uniform_set(Mesh::Surface *p_surface) {
	p_surface->batch_ready = false;
	if (p_surface->batch_uniform_set.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_uniform_set);
		p_surface->batch_uniform_set = RID();
	}
	if (p_surface->batch_pool_buffer.is_null() || p_surface->batch_task_buffer.is_null() || p_surface->batch_params_buffer.is_null()) {
		return;
	}
	Vector<RD::Uniform> uniforms;
	{
		RD::Uniform u;
		u.binding = 1;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_surface->batch_pool_buffer);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 2;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_surface->batch_task_buffer);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 3;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_surface->batch_params_buffer);
		uniforms.push_back(u);
	}
	p_surface->batch_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[SkeletonShader::SHADER_MODE_BATCHED_3D], SkeletonShader::UNIFORM_SET_INSTANCE);
	p_surface->batch_ready = p_surface->batch_uniform_set.is_valid();
}

void MeshStorage::_skinning_pool_invalidate_instances(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface) {
	for (MeshInstance *mi : p_mesh->instances) {
		if (p_surface_index >= mi->surfaces.size()) {
			continue;
		}
		MeshInstance::Surface &mis = mi->surfaces[p_surface_index];
		if (mis.batch_slot == UINT32_MAX) {
			continue;
		}
		_mesh_instance_release_cached_versions(p_surface, &mis);
		mi->skeleton_version = 0;
		mi->dirty = true;
		if (!mi->array_update_list.in_list()) {
			dirty_mesh_instance_arrays.add(&mi->array_update_list);
		}
	}
}

void MeshStorage::_skinning_pool_resize(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface, uint32_t p_new_capacity) {
	// +2 uint32 trailing slack so the last vertex's 4-component normal attribute read
	// (8 bytes at the final 4-byte normal slot) stays inside the buffer without
	// shifting any slot boundary (slot offsets are exact batch_slice_bytes).
	RID new_buffer = RD::get_singleton()->vertex_buffer_create(uint64_t(p_surface->batch_slice_bytes) * p_new_capacity + 4, Vector<uint8_t>(), RD::BUFFER_CREATION_AS_STORAGE_BIT);
	_skinning_pool_invalidate_instances(p_mesh, p_surface_index, p_surface);
	// Free the set-0 uniform set explicitly before its dependent pool buffer:
	// RD::free_rid(buffer) frees dependent uniform sets automatically.
	if (p_surface->batch_uniform_set.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_uniform_set);
		p_surface->batch_uniform_set = RID();
	}
	RID old_buffer = p_surface->batch_pool_buffer;
	p_surface->batch_pool_buffer = new_buffer;
	p_surface->batch_pool_capacity = p_new_capacity;
	// Replicated attribute data per slot for base-vertex draws (color/uv/custom).
	// Free/replace it and all batch vertex arrays (which reference both buffers)
	// before freeing the old buffers.
	if (p_surface->batch_shared_vao_eligible && p_surface->attribute_buffer_size > 0) {
		const uint32_t attr_size = p_surface->attribute_buffer_size;
		const uint64_t total_attr_size = uint64_t(attr_size) * p_new_capacity;
		Vector<uint8_t> replicated;
		replicated.resize_uninitialized(total_attr_size);
		for (uint32_t i = 0; i < p_new_capacity; i++) {
			memcpy(replicated.ptrw() + uint64_t(i) * attr_size, p_surface->attribute_data.ptr(), attr_size);
		}
		RID new_attr_buffer = RD::get_singleton()->vertex_buffer_create(total_attr_size, replicated);
		_mesh_surface_release_batch_versions(p_surface);
		RID old_attr_buffer = p_surface->batch_attribute_buffer;
		p_surface->batch_attribute_buffer = new_attr_buffer;
		p_surface->batch_attribute_capacity = p_new_capacity;
		if (old_attr_buffer.is_valid()) {
			RD::get_singleton()->free_rid(old_attr_buffer);
		}
	} else {
		_mesh_surface_release_batch_versions(p_surface);
	}
	if (old_buffer.is_valid()) {
		RD::get_singleton()->free_rid(old_buffer);
	}
	_skinning_pool_rebuild_uniform_set(p_surface);
}

void MeshStorage::_skinning_pool_ensure_task_capacity(Mesh::Surface *p_surface, uint32_t p_task_count) {
	if (p_surface->batch_task_buffer.is_valid() && p_task_count <= p_surface->batch_task_capacity) {
		return;
	}
	uint32_t new_capacity = MAX(4u, p_surface->batch_task_capacity);
	while (new_capacity < p_task_count) {
		new_capacity *= 2;
	}
	RID new_buffer = RD::get_singleton()->storage_buffer_create(new_capacity * 2 * sizeof(uint32_t));
	// Detach the uniform set before replacing its dependent task buffer.
	if (p_surface->batch_uniform_set.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_uniform_set);
		p_surface->batch_uniform_set = RID();
	}
	RID old_buffer = p_surface->batch_task_buffer;
	p_surface->batch_task_buffer = new_buffer;
	p_surface->batch_task_capacity = new_capacity;
	if (old_buffer.is_valid()) {
		RD::get_singleton()->free_rid(old_buffer);
	}
	if (p_surface->batch_pool_buffer.is_valid() && p_surface->batch_params_buffer.is_valid()) {
		_skinning_pool_rebuild_uniform_set(p_surface);
	}
}

void MeshStorage::_skinning_pool_ensure_capacity(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface, uint32_t p_required_capacity) {
	if (p_required_capacity <= p_surface->batch_pool_capacity) {
		return;
	}
	// Scene construction usually adds all instances before the first skinning
	// update, so the initial allocation is exact (no power-of-two slack and no
	// repeated resize/transient peaks). Runtime growth uses a modest increment
	// to avoid frequent reallocations/invalidations for dynamic scenes.
	uint32_t new_capacity = p_surface->batch_pool_capacity;
	if (new_capacity == 0) {
		new_capacity = p_required_capacity;
	} else {
		new_capacity += MAX(32u, new_capacity / 8u);
		if (new_capacity < p_required_capacity) {
			new_capacity = p_required_capacity;
		}
	}
	_skinning_pool_resize(p_mesh, p_surface_index, p_surface, new_capacity);
}

uint32_t MeshStorage::_skinning_pool_alloc_slot(Mesh *p_mesh, uint32_t p_surface_index, Mesh::Surface *p_surface) {
	uint32_t slot;
	if (!p_surface->batch_free_slots.is_empty()) {
		slot = p_surface->batch_free_slots[p_surface->batch_free_slots.size() - 1];
		p_surface->batch_free_slots.resize(p_surface->batch_free_slots.size() - 1);
	} else {
		slot = p_surface->batch_next_slot++;
	}
	if (p_surface->batch_next_slot > p_surface->batch_pool_capacity && !p_surface->batch_pool_grow_pending) {
		p_surface->batch_pool_grow_pending = true;
		PendingPoolGrow pending;
		pending.mesh = p_mesh;
		pending.surface_index = p_surface_index;
		pending.surface = p_surface;
		pending_pool_grows.push_back(pending);
	}
	if (p_surface->batch_params_buffer.is_null()) {
		Vector<uint8_t> zeros;
		zeros.resize_initialized(sizeof(SkeletonShader::PushConstant));
		p_surface->batch_params_buffer = RD::get_singleton()->storage_buffer_create(zeros.size(), zeros);
		p_surface->batch_last_task_count = UINT32_MAX;
	}
	_skinning_pool_ensure_task_capacity(p_surface, 4);
	if (p_surface->batch_uniform_set.is_null()) {
		_skinning_pool_rebuild_uniform_set(p_surface);
	}
	return slot;
}

void MeshStorage::_skinning_pool_free_buffers(Mesh::Surface *p_surface) {
	p_surface->batch_ready = false;
	if (p_surface->batch_pool_grow_pending) {
		for (uint32_t i = 0; i < pending_pool_grows.size(); i++) {
			if (pending_pool_grows[i].surface == p_surface) {
				pending_pool_grows[i] = pending_pool_grows[pending_pool_grows.size() - 1];
				pending_pool_grows.resize(pending_pool_grows.size() - 1);
				break;
			}
		}
		p_surface->batch_pool_grow_pending = false;
	}
	_mesh_surface_release_batch_versions(p_surface);
	if (p_surface->batch_attribute_buffer.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_attribute_buffer);
		p_surface->batch_attribute_buffer = RID();
	}
	p_surface->batch_attribute_capacity = 0;
	if (p_surface->batch_uniform_set.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_uniform_set);
		p_surface->batch_uniform_set = RID();
	}
	if (p_surface->batch_pool_buffer.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_pool_buffer);
		p_surface->batch_pool_buffer = RID();
	}
	if (p_surface->batch_task_buffer.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_task_buffer);
		p_surface->batch_task_buffer = RID();
	}
	if (p_surface->batch_params_buffer.is_valid()) {
		RD::get_singleton()->free_rid(p_surface->batch_params_buffer);
		p_surface->batch_params_buffer = RID();
	}
	p_surface->batch_pool_capacity = 0;
	p_surface->batch_next_slot = 0;
	p_surface->batch_task_capacity = 0;
	p_surface->batch_free_slots.clear();
	p_surface->batch_task_data.clear();
	p_surface->batch_frame_stamp = 0;
	p_surface->batch_last_task_count = UINT32_MAX;
}

void MeshStorage::_fill_batch_push_constant(const Mesh::Surface *p_surface, uint32_t p_task_count, SkeletonShader::PushConstant &r_pc) const {
	r_pc.has_normal = (p_surface->format & RSE::ARRAY_FORMAT_NORMAL) ? 1u : 0u;
	r_pc.has_tangent = (p_surface->format & RSE::ARRAY_FORMAT_TANGENT) ? 1u : 0u;
	r_pc.has_skeleton = 1u;
	r_pc.has_blend_shape = 0u;
	r_pc.normal_tangent_stride = r_pc.has_normal + r_pc.has_tangent;
	r_pc.vertex_count = p_surface->vertex_count;
	r_pc.vertex_stride = ((p_surface->batch_slice_bytes / p_surface->vertex_count) / 4) - r_pc.normal_tangent_stride;
	r_pc.skin_stride = (p_surface->skin_buffer_size / p_surface->vertex_count) / 4;
	r_pc.skin_weight_offset = (p_surface->format & RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS) ? 4u : 2u;
	r_pc.skeleton_transform_x[0] = 1.0f;
	r_pc.skeleton_transform_x[1] = 0.0f;
	r_pc.skeleton_transform_y[0] = 0.0f;
	r_pc.skeleton_transform_y[1] = 1.0f;
	r_pc.skeleton_transform_offset[0] = 0.0f;
	r_pc.skeleton_transform_offset[1] = 0.0f;
	r_pc.inverse_transform_x[0] = 1.0f;
	r_pc.inverse_transform_x[1] = 0.0f;
	r_pc.inverse_transform_y[0] = 0.0f;
	r_pc.inverse_transform_y[1] = 1.0f;
	r_pc.inverse_transform_offset[0] = 0.0f;
	r_pc.inverse_transform_offset[1] = 0.0f;
	r_pc.blend_shape_count = 0;
	r_pc.normalized_blend_shapes = 0;
	// In MODE_BATCHED this field carries the number of tasks in the dispatch.
	r_pc.bone_offset = p_task_count;
}

void MeshStorage::_mesh_instance_convert_batched_to_legacy(MeshInstance *p_mi, uint32_t p_surface_index) {
	if (p_surface_index >= p_mi->surfaces.size() || p_surface_index >= p_mi->mesh->surface_count) {
		return;
	}
	MeshInstance::Surface &mis = p_mi->surfaces[p_surface_index];
	if (mis.batch_slot == UINT32_MAX) {
		return;
	}
	Mesh::Surface *ms = p_mi->mesh->surfaces[p_surface_index];
	uint32_t slot = mis.batch_slot;
	mis.batch_slot = UINT32_MAX;
	if (ms != nullptr) {
		if (slot < ms->batch_next_slot) {
			ms->batch_free_slots.push_back(slot);
		}
		_mesh_instance_release_cached_versions(ms, &mis);
		// The batched shared vertex array is no longer used for this instance.
		ms->cache_generation = s_surface_cache_generation.fetch_add(1, std::memory_order_relaxed);
	}
	mis.current_buffer = 0;
	mis.previous_buffer = 0;
	mis.last_change = 0;
	mis.params_buffer_initialized = false;
	mis.params_bone_offset = 0;
	mis.vertex_buffer[0] = RID();
	mis.vertex_buffer[1] = RID();
	mis.uniform_set[0] = RID();
	mis.uniform_set[1] = RID();
	_mesh_instance_add_surface_buffer(p_mi, p_mi->mesh, &mis, p_surface_index, 0);
	p_mi->skeleton_version = 0;
	p_mi->dirty = true;
	if (!p_mi->array_update_list.in_list()) {
		dirty_mesh_instance_arrays.add(&p_mi->array_update_list);
	}
}

void MeshStorage::_skinning_convert_all_batched_to_legacy() {
	uint32_t rid_count = mesh_instance_owner.get_rid_count();
	if (rid_count == 0) {
		return;
	}
	Vector<RID> rids;
	rids.resize(rid_count);
	mesh_instance_owner.fill_owned_buffer(rids.ptrw());
	for (uint32_t r = 0; r < rid_count; r++) {
		MeshInstance *mi = mesh_instance_owner.get_or_null(rids[r]);
		if (mi == nullptr) {
			continue;
		}
		for (uint32_t i = 0; i < mi->surfaces.size(); i++) {
			if (mi->surfaces[i].batch_slot != UINT32_MAX) {
				_mesh_instance_convert_batched_to_legacy(mi, i);
			}
		}
	}
	for (PendingPoolGrow &request : pending_pool_grows) {
		request.surface->batch_pool_grow_pending = false;
	}
	pending_pool_grows.clear();
}

void MeshStorage::_mesh_instance_remove_surface(MeshInstance *mi, int p_surface) {
	MeshInstance::Surface &surface = mi->surfaces[p_surface];

	if (surface.batch_slot != UINT32_MAX) {
		if (mi->mesh != nullptr && p_surface >= 0 && (uint32_t)p_surface < mi->mesh->surface_count) {
			Mesh::Surface *ms = mi->mesh->surfaces[p_surface];
			if (ms != nullptr && surface.batch_slot < ms->batch_next_slot) {
				ms->batch_free_slots.push_back(surface.batch_slot);
			}
		}
		surface.batch_slot = UINT32_MAX;
	}

	if (surface.versions) {
		for (uint32_t j = 0; j < surface.version_count; j++) {
			RD::get_singleton()->free_rid(surface.versions[j].vertex_array);
		}
		memfree(surface.versions);
	}
	for (uint32_t i = 0; i < 2; i++) {
		if (surface.vertex_buffer[i].is_valid()) {
			RD::get_singleton()->free_rid(surface.vertex_buffer[i]);
		}
	}
	if (surface.params_buffer.is_valid()) {
		RD::get_singleton()->free_rid(surface.params_buffer);
	}

	mi->surfaces.remove_at(p_surface);

	if (mi->surfaces.is_empty()) {
		if (mi->blend_weights_buffer.is_valid()) {
			RD::get_singleton()->free_rid(mi->blend_weights_buffer);
			mi->blend_weights_buffer = RID();
		}

		mi->blend_weights.clear();
		mi->weights_dirty = false;
		mi->skeleton_version = 0;
	}
	mi->dirty = true;
}

void MeshStorage::mesh_instance_check_for_update(RID p_mesh_instance) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);

	bool needs_update = mi->dirty;

	if (mi->weights_dirty && !mi->weight_update_list.in_list()) {
		dirty_mesh_instance_weights.add(&mi->weight_update_list);
		needs_update = true;
	}

	if (mi->array_update_list.in_list()) {
		return;
	}

	if (!needs_update && mi->skeleton.is_valid()) {
		Skeleton *sk = skeleton_owner.get_or_null(mi->skeleton);
		if (sk && sk->version != mi->skeleton_version) {
			needs_update = true;
		}
	}

	if (needs_update) {
		dirty_mesh_instance_arrays.add(&mi->array_update_list);
	}
}

void MeshStorage::mesh_instance_set_canvas_item_transform(RID p_mesh_instance, const Transform2D &p_transform) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	mi->canvas_item_transform_2d = p_transform;
}

/**
 * Updates dirty mesh-instance arrays and dispatches GPU skinning work.
 *
 * Purpose: Uploads blend weights, prepares per-instance/legacy skinning
 * buffers, collects M4 batched-skinning tasks per shared mesh surface and
 * records the batched compute dispatches for the current frame.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears dirty mesh-instance flags/lists, updates skeleton
 * versions, may resize skinning pools/task buffers, uploads parameter/task
 * buffers and records compute dispatches.
 * Thread safety: Render-thread only.
 * Performance: Linear over dirty mesh instances and their surfaces; batched
 * surfaces use a single dispatch with compact 8-byte task records.
 * Limitations: Requires atlas mode for the M4 batched path; motion-vector
 * rendering keeps the legacy per-instance path.
 */
void MeshStorage::update_mesh_instances() {
	GodotProfileZone("MeshStorage::update_mesh_instances");
	RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_SKINNING);
#ifdef GPU_TRANSACTION_PROFILER_ENABLED
	GpuTxnPassScope gpu_txn_skinning_scope(GpuTxnPass::SKINNING);
#endif
	uint32_t skinning_dispatches = 0;
	uint32_t skinning_tasks = 0;
	while (dirty_mesh_instance_weights.first()) {
		MeshInstance *mi = dirty_mesh_instance_weights.first()->self();

		if (mi->blend_weights_buffer.is_valid()) {
			RD::get_singleton()->buffer_update(mi->blend_weights_buffer, 0, mi->blend_weights.size() * sizeof(float), mi->blend_weights.ptr());
		}
		dirty_mesh_instance_weights.remove(&mi->weight_update_list);
		mi->weights_dirty = false;
	}
	if (dirty_mesh_instance_arrays.first() == nullptr) {
		GDR::record_animation_skinning_dispatches(0);
		GDR::record_animation_skinning_tasks(0);
		return; //nothing to do
	}

	// Pre-pass: prepare motion-vector buffers, refresh per-surface parameter buffers
	// (buffer updates are forbidden once a compute list is active), and collect
	// legacy dispatches grouped by shared surface uniform set plus M4 batched tasks
	// grouped per mesh surface.
	uint64_t frame = RSG::rasterizer->get_frame_number();
	bool uses_motion_vectors = (RSG::viewport->get_num_viewports_with_motion_vectors() > 0) || (RendererCompositorStorage::get_singleton()->get_num_compositor_effects_with_motion_vectors() > 0);
	int skinning_batch_count = 0;
	const uint64_t skinning_batch_pass = ++skinning_batch_pass_counter;
	bool any_atlas = use_skeleton_atlas && skeleton_atlas_uniform_set.is_valid();
	const bool use_batched_skinning = use_skeleton_atlas && any_atlas && !uses_motion_vectors;
	if (use_skeleton_atlas && uses_motion_vectors) {
		// Motion-vector double buffering still uses the legacy per-instance buffers.
		_skinning_convert_all_batched_to_legacy();
	}
	const uint64_t batch_frame = ++skinning_batch_frame_stamp;
	skinning_batched_surfaces.clear();

	// Deferred M4 pool allocation: slot IDs are assigned when mesh instances are
	// added, but the GPU pool buffer is allocated here once the instances that
	// will actually be skinned are known. This keeps scene construction to one
	// exact-size allocation per surface instead of a doubling chain with old/new
	// buffers coexisting, and costs nothing in steady state (only surfaces with
	// a pending growth are visited).
	if (use_batched_skinning && !pending_pool_grows.is_empty()) {
		const uint32_t pending_count = pending_pool_grows.size();
		for (uint32_t i = 0; i < pending_count; i++) {
			const PendingPoolGrow request = pending_pool_grows[i];
			request.surface->batch_pool_grow_pending = false;
			if (request.surface_index >= request.mesh->surface_count || request.mesh->surfaces[request.surface_index] != request.surface) {
				continue;
			}
			_skinning_pool_ensure_capacity(request.mesh, request.surface_index, request.surface, request.surface->batch_next_slot);
		}
		pending_pool_grows.clear();
	}

	// Consecutive dirty parts usually belong to the same skeleton (parts are
	// collected in instance order), so cache the last RID -> Skeleton lookup and
	// derived validity flags instead of hashing the skeleton owner map for every
	// skinned mesh part every frame.
	RID last_sk_rid;
	Skeleton *last_sk = nullptr;
	bool last_sk_valid = false;
	bool last_sk_is_2d = false;
	while (dirty_mesh_instance_arrays.first()) {
		MeshInstance *mi = dirty_mesh_instance_arrays.first()->self();

		Skeleton *sk = nullptr;
		bool sk_valid = false;
		bool sk_is_2d = false;
		if (mi->skeleton.is_valid() && mi->skeleton == last_sk_rid) {
			sk = last_sk;
			sk_valid = last_sk_valid;
			sk_is_2d = last_sk_is_2d;
		} else {
			sk = skeleton_owner.get_or_null(mi->skeleton);
			sk_valid = sk != nullptr && !sk->use_2d && sk->size > 0 && _skeleton_has_data(sk);
			sk_is_2d = sk != nullptr && sk->use_2d;
			last_sk_rid = mi->skeleton;
			last_sk = sk;
			last_sk_valid = sk_valid;
			last_sk_is_2d = sk_is_2d;
		}
		const bool can_batch_skinning = use_batched_skinning && sk_valid;

		for (uint32_t i = 0; i < mi->surfaces.size(); i++) {
			MeshInstance::Surface &mi_surf = mi->surfaces[i];
			Mesh::Surface *mesh_surface = mi->mesh->surfaces[i];

			if (mi_surf.batch_slot != UINT32_MAX) {
				const bool can_batch = can_batch_skinning && mesh_surface->batch_ready &&
						mesh_surface->uniform_set.is_valid() && mesh_surface->vertex_count > 0 &&
						mi_surf.batch_slot < mesh_surface->batch_pool_capacity;
				if (can_batch) {
					if (mesh_surface->batch_frame_stamp != batch_frame) {
						mesh_surface->batch_frame_stamp = batch_frame;
						mesh_surface->batch_task_data.clear();
						skinning_batched_surfaces.push_back(mesh_surface);
					}
					mesh_surface->batch_task_data.push_back({ mi_surf.batch_slot * (mesh_surface->batch_slice_bytes / sizeof(uint32_t)), sk->atlas_offset });
					skinning_tasks++;
					mi_surf.previous_buffer = mi_surf.current_buffer;
					mi_surf.last_change = frame;
					continue;
				}
				_mesh_instance_convert_batched_to_legacy(mi, i);
			}

			if (mi_surf.uniform_set[0].is_null() || mesh_surface->uniform_set.is_null()) {
				// Skip over mesh instances that don't require their own uniform buffers.
				continue;
			}

			mi_surf.previous_buffer = mi_surf.current_buffer;

			if (uses_motion_vectors && mi_surf.last_change && (frame - mi_surf.last_change) <= 2) {
				// Use a 2-frame tolerance so that stepped skeletal animations have correct motion vectors
				// (stepped animation is common for distant NPCs).
				uint32_t new_buffer_index = mi_surf.current_buffer ^ 1;

				if (mi_surf.uniform_set[new_buffer_index].is_null()) {
					// Create the new vertex buffer on demand where the result for the current frame will be stored.
					_mesh_instance_add_surface_buffer(mi, mi->mesh, &mi_surf, i, new_buffer_index);
				}

				mi_surf.current_buffer = new_buffer_index;
			}

			mi_surf.last_change = frame;

			RID mi_surface_uniform_set = mi_surf.uniform_set[mi_surf.current_buffer];
			if (mi_surface_uniform_set.is_null()) {
				continue;
			}

			bool array_is_2d = mesh_surface->format & RSE::ARRAY_FLAG_USE_2D_VERTICES;
			const uint32_t vertex_count = mesh_surface->vertex_count;
			const uint32_t new_bone_offset = (use_skeleton_atlas && sk) ? sk->atlas_offset : 0;
			const bool dynamic_params = array_is_2d || sk_is_2d;
			const bool need_params_update = !mi_surf.params_buffer_initialized || dynamic_params || mi_surf.params_bone_offset != new_bone_offset;
			if (need_params_update) {
				SkeletonShader::PushConstant push_constant;

				push_constant.has_normal = mesh_surface->format & RSE::ARRAY_FORMAT_NORMAL;
				push_constant.has_tangent = mesh_surface->format & RSE::ARRAY_FORMAT_TANGENT;
				push_constant.has_skeleton = sk != nullptr && sk->use_2d == array_is_2d && (mesh_surface->format & RSE::ARRAY_FORMAT_BONES);
				push_constant.has_blend_shape = mi->mesh->blend_shape_count > 0;

				push_constant.normal_tangent_stride = (push_constant.has_normal ? 1 : 0) + (push_constant.has_tangent ? 1 : 0);

				push_constant.vertex_count = vertex_count;
				push_constant.vertex_stride = ((mesh_surface->vertex_buffer_size / vertex_count) / 4) - push_constant.normal_tangent_stride;
				push_constant.skin_stride = (mesh_surface->skin_buffer_size / vertex_count) / 4;
				push_constant.skin_weight_offset = (mesh_surface->format & RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS) ? 4 : 2;

				if (sk_is_2d) {
					Transform2D transform = mi->canvas_item_transform_2d.affine_inverse() * sk->base_transform_2d;
					push_constant.skeleton_transform_x[0] = transform.columns[0][0];
					push_constant.skeleton_transform_x[1] = transform.columns[0][1];
					push_constant.skeleton_transform_y[0] = transform.columns[1][0];
					push_constant.skeleton_transform_y[1] = transform.columns[1][1];
					push_constant.skeleton_transform_offset[0] = transform.columns[2][0];
					push_constant.skeleton_transform_offset[1] = transform.columns[2][1];

					Transform2D inverse_transform = transform.affine_inverse();
					push_constant.inverse_transform_x[0] = inverse_transform.columns[0][0];
					push_constant.inverse_transform_x[1] = inverse_transform.columns[0][1];
					push_constant.inverse_transform_y[0] = inverse_transform.columns[1][0];
					push_constant.inverse_transform_y[1] = inverse_transform.columns[1][1];
					push_constant.inverse_transform_offset[0] = inverse_transform.columns[2][0];
					push_constant.inverse_transform_offset[1] = inverse_transform.columns[2][1];
				} else {
					// Identity transform values for the 3D path.
					push_constant.skeleton_transform_x[0] = 1.0f;
					push_constant.skeleton_transform_x[1] = 0.0f;
					push_constant.skeleton_transform_y[0] = 0.0f;
					push_constant.skeleton_transform_y[1] = 1.0f;
					push_constant.skeleton_transform_offset[0] = 0.0f;
					push_constant.skeleton_transform_offset[1] = 0.0f;
					push_constant.inverse_transform_x[0] = 1.0f;
					push_constant.inverse_transform_x[1] = 0.0f;
					push_constant.inverse_transform_y[0] = 0.0f;
					push_constant.inverse_transform_y[1] = 1.0f;
					push_constant.inverse_transform_offset[0] = 0.0f;
					push_constant.inverse_transform_offset[1] = 0.0f;
				}

				push_constant.blend_shape_count = mi->mesh->blend_shape_count;
				push_constant.normalized_blend_shapes = mi->mesh->blend_shape_mode == RSE::BLEND_SHAPE_MODE_NORMALIZED;
				push_constant.bone_offset = new_bone_offset;

				RD::get_singleton()->buffer_update(mi_surf.params_buffer, 0, sizeof(SkeletonShader::PushConstant), &push_constant);
				mi_surf.params_buffer_initialized = true;
				mi_surf.params_bone_offset = new_bone_offset;
			}

			const RID skeleton_set = any_atlas ? skeleton_atlas_uniform_set : ((sk && sk->uniform_set_mi.is_valid()) ? sk->uniform_set_mi : skeleton_shader.default_skeleton_uniform_set);

			int batch_index;
			if (mesh_surface->skinning_batch_pass == skinning_batch_pass) {
				batch_index = mesh_surface->skinning_batch_index;
			} else {
				if (skinning_batch_count < (int)skinning_batches.size()) {
					skinning_batches[skinning_batch_count].surface_uniform_set = mesh_surface->uniform_set;
					skinning_batches[skinning_batch_count].array_is_2d = array_is_2d;
					skinning_batches[skinning_batch_count].tasks.clear();
				} else {
					SkinningDispatchBatch batch;
					batch.surface_uniform_set = mesh_surface->uniform_set;
					batch.array_is_2d = array_is_2d;
					skinning_batches.push_back(batch);
				}
				batch_index = skinning_batch_count++;
				mesh_surface->skinning_batch_pass = skinning_batch_pass;
				mesh_surface->skinning_batch_index = batch_index;
			}
			SkinningDispatchTask task;
			task.instance_uniform_set = mi_surface_uniform_set;
			task.skeleton_uniform_set = skeleton_set;
			task.vertex_count = vertex_count;
			skinning_batches[batch_index].tasks.push_back(task);
			skinning_dispatches++;
			skinning_tasks++;
		}

		mi->dirty = false;
		if (sk) {
			mi->skeleton_version = sk->version;
		}
		dirty_mesh_instance_arrays.remove(&mi->array_update_list);
	}

	// Batched skinning buffer updates must happen before any compute list is active.
	for (Mesh::Surface *ms : skinning_batched_surfaces) {
		const uint32_t task_count = ms->batch_task_data.size();
		if (task_count == 0) {
			continue;
		}
		_skinning_pool_ensure_task_capacity(ms, task_count);
		RD::get_singleton()->buffer_update(ms->batch_task_buffer, 0, ms->batch_task_data.size() * sizeof(Mesh::Surface::BatchTask), ms->batch_task_data.ptr());
		if (ms->batch_last_task_count != task_count) {
			SkeletonShader::PushConstant push_constant;
			_fill_batch_push_constant(ms, task_count, push_constant);
			RD::get_singleton()->buffer_update(ms->batch_params_buffer, 0, sizeof(SkeletonShader::PushConstant), &push_constant);
			ms->batch_last_task_count = task_count;
		}
	}

	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	for (int b = 0; b < skinning_batch_count; b++) {
		SkinningDispatchBatch &batch = skinning_batches[b];
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, skeleton_shader.pipeline[batch.array_is_2d ? SkeletonShader::SHADER_MODE_2D : SkeletonShader::SHADER_MODE_3D]);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, batch.surface_uniform_set, SkeletonShader::UNIFORM_SET_SURFACE);
		if (any_atlas) {
			RD::get_singleton()->compute_list_bind_uniform_set(compute_list, skeleton_atlas_uniform_set, SkeletonShader::UNIFORM_SET_SKELETON);
		}
		for (uint32_t t = 0; t < batch.tasks.size(); t++) {
			const SkinningDispatchTask &task = batch.tasks[t];
			RD::get_singleton()->compute_list_bind_uniform_set(compute_list, task.instance_uniform_set, SkeletonShader::UNIFORM_SET_INSTANCE);
			if (!any_atlas) {
				RD::get_singleton()->compute_list_bind_uniform_set(compute_list, task.skeleton_uniform_set, SkeletonShader::UNIFORM_SET_SKELETON);
			}
			RD::get_singleton()->compute_list_dispatch_threads(compute_list, task.vertex_count, 1, 1);
		}
	}
	for (Mesh::Surface *ms : skinning_batched_surfaces) {
		const uint32_t task_count = ms->batch_task_data.size();
		if (task_count == 0) {
			continue;
		}
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, skeleton_shader.pipeline[SkeletonShader::SHADER_MODE_BATCHED_3D]);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, ms->batch_uniform_set, SkeletonShader::UNIFORM_SET_INSTANCE);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, ms->uniform_set, SkeletonShader::UNIFORM_SET_SURFACE);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, skeleton_atlas_uniform_set, SkeletonShader::UNIFORM_SET_SKELETON);
		const uint64_t total_threads = uint64_t(task_count) * uint64_t(ms->vertex_count);
		const uint32_t groups = uint32_t((total_threads + 63) / 64);
		RD::get_singleton()->compute_list_dispatch(compute_list, groups, 1, 1);
		skinning_dispatches++;
	}
	RD::get_singleton()->compute_list_end();
	GDR::record_animation_skinning_dispatches(skinning_dispatches);
	GDR::record_animation_skinning_tasks(skinning_tasks);

	RuntimeProfiler *runtime_profiler = RuntimeProfiler::get_singleton();
	if (runtime_profiler != nullptr && runtime_profiler->is_enabled()) {
		runtime_profiler->record_frame_counter(RuntimeProfiler::COUNTER_SKINNING_DISPATCHES, skinning_dispatches);
	}
}

RD::VertexFormatID MeshStorage::_mesh_surface_generate_vertex_format(uint64_t p_surface_format, uint64_t p_input_mask, bool p_instanced_surface, bool p_input_motion_vectors, bool p_point_size_emulated, uint32_t &r_position_stride, bool p_batched_interleaved) {
	Vector<RD::VertexAttribute> attributes;
	uint32_t normal_tangent_stride = 0;
	uint32_t attribute_stride = 0;
	uint32_t skin_stride = 0;

	r_position_stride = 0;

	for (int i = 0; i < RSE::ARRAY_INDEX; i++) {
		RD::VertexAttribute vd;
		vd.location = i;

		if (!(p_surface_format & (1ULL << i))) {
			vd.stride = 0;
			switch (i) {
				case RSE::ARRAY_VERTEX:
				case RSE::ARRAY_NORMAL:
					vd.format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
					break;
				case RSE::ARRAY_TEX_UV:
				case RSE::ARRAY_TEX_UV2:
					vd.format = RD::DATA_FORMAT_R32G32_SFLOAT;
					break;
				case RSE::ARRAY_BONES:
					vd.format = RD::DATA_FORMAT_R32G32B32A32_UINT;
					break;
				case RSE::ARRAY_TANGENT:
				case RSE::ARRAY_COLOR:
				case RSE::ARRAY_CUSTOM0:
				case RSE::ARRAY_CUSTOM1:
				case RSE::ARRAY_CUSTOM2:
				case RSE::ARRAY_CUSTOM3:
				case RSE::ARRAY_WEIGHTS:
					vd.format = RD::DATA_FORMAT_R32G32B32A32_SFLOAT;
					break;
				default:
					DEV_ASSERT(false && "Unknown vertex format element.");
					break;
			}
		} else {
			// Mark that it needs a stride set (default uses 0).
			vd.stride = 1;

			switch (i) {
				case RSE::ARRAY_VERTEX: {
					vd.offset = r_position_stride;

					if (p_surface_format & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
						vd.format = RD::DATA_FORMAT_R32G32_SFLOAT;
						r_position_stride = sizeof(float) * 2;
					} else {
						if (!p_instanced_surface && !p_batched_interleaved && (p_surface_format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
							vd.format = RD::DATA_FORMAT_R16G16B16A16_UNORM;
							r_position_stride = sizeof(uint16_t) * 4;
						} else {
							vd.format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
							r_position_stride = sizeof(float) * 3;
						}
					}

				} break;
				case RSE::ARRAY_NORMAL: {
					if (p_batched_interleaved) {
						// M4 interleaved pool layout: [position][normal(+tangent)] per
						// vertex so every batched instance of this surface shares one
						// vertex array and the draw's base vertex selects the slice.
						// The normal attribute always keeps the 4-component format used
						// by the MeshInstance path: the scene shader's attribute decoder
						// treats a 2-component input (zw defaulting to 0,1) as the
						// compressed tangent-rotation encoding and mangles the normal.
						vd.offset = r_position_stride;
						vd.format = RD::DATA_FORMAT_R16G16B16A16_UNORM;
						normal_tangent_stride += (p_surface_format & RSE::ARRAY_FORMAT_TANGENT) ? sizeof(uint16_t) * 4 : sizeof(uint16_t) * 2;
					} else {
						vd.offset = 0;

						if (!p_instanced_surface && (p_surface_format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
							vd.format = RD::DATA_FORMAT_R16G16_UNORM;
							normal_tangent_stride += sizeof(uint16_t) * 2;
						} else {
							vd.format = RD::DATA_FORMAT_R16G16B16A16_UNORM;
							// A small trick here: if we are uncompressed and we have normals, but no tangents. We need
							// the shader to think there are 4 components to "axis_tangent_attrib". So we give a size of 4,
							// but a stride based on only having 2 elements.
							if (!(p_surface_format & RSE::ARRAY_FORMAT_TANGENT)) {
								normal_tangent_stride += sizeof(uint16_t) * 2;
							} else {
								normal_tangent_stride += sizeof(uint16_t) * 4;
							}
						}
					}
				} break;
				case RSE::ARRAY_TANGENT: {
					vd.stride = 0;
					vd.format = RD::DATA_FORMAT_R32G32B32A32_SFLOAT;
				} break;
				case RSE::ARRAY_COLOR: {
					vd.offset = attribute_stride;

					vd.format = RD::DATA_FORMAT_R8G8B8A8_UNORM;
					attribute_stride += sizeof(int8_t) * 4;
				} break;
				case RSE::ARRAY_TEX_UV: {
					vd.offset = attribute_stride;
					if (p_surface_format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
						vd.format = RD::DATA_FORMAT_R16G16_UNORM;
						attribute_stride += sizeof(uint16_t) * 2;
					} else {
						vd.format = RD::DATA_FORMAT_R32G32_SFLOAT;
						attribute_stride += sizeof(float) * 2;
					}

				} break;
				case RSE::ARRAY_TEX_UV2: {
					vd.offset = attribute_stride;
					if (p_surface_format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
						vd.format = RD::DATA_FORMAT_R16G16_UNORM;
						attribute_stride += sizeof(uint16_t) * 2;
					} else {
						vd.format = RD::DATA_FORMAT_R32G32_SFLOAT;
						attribute_stride += sizeof(float) * 2;
					}
				} break;
				case RSE::ARRAY_CUSTOM0:
				case RSE::ARRAY_CUSTOM1:
				case RSE::ARRAY_CUSTOM2:
				case RSE::ARRAY_CUSTOM3: {
					vd.offset = attribute_stride;

					int idx = i - RSE::ARRAY_CUSTOM0;
					const uint32_t fmt_shift[RSE::ARRAY_CUSTOM_COUNT] = { RSE::ARRAY_FORMAT_CUSTOM0_SHIFT, RSE::ARRAY_FORMAT_CUSTOM1_SHIFT, RSE::ARRAY_FORMAT_CUSTOM2_SHIFT, RSE::ARRAY_FORMAT_CUSTOM3_SHIFT };
					uint32_t fmt = (p_surface_format >> fmt_shift[idx]) & RSE::ARRAY_FORMAT_CUSTOM_MASK;
					const uint32_t fmtsize[RSE::ARRAY_CUSTOM_MAX] = { 4, 4, 4, 8, 4, 8, 12, 16 };
					const RD::DataFormat fmtrd[RSE::ARRAY_CUSTOM_MAX] = { RD::DATA_FORMAT_R8G8B8A8_UNORM, RD::DATA_FORMAT_R8G8B8A8_SNORM, RD::DATA_FORMAT_R16G16_SFLOAT, RD::DATA_FORMAT_R16G16B16A16_SFLOAT, RD::DATA_FORMAT_R32_SFLOAT, RD::DATA_FORMAT_R32G32_SFLOAT, RD::DATA_FORMAT_R32G32B32_SFLOAT, RD::DATA_FORMAT_R32G32B32A32_SFLOAT };
					vd.format = fmtrd[fmt];
					attribute_stride += fmtsize[fmt];
				} break;
				case RSE::ARRAY_BONES: {
					vd.offset = skin_stride;

					vd.format = RD::DATA_FORMAT_R16G16B16A16_UINT;
					skin_stride += sizeof(int16_t) * 4;
				} break;
				case RSE::ARRAY_WEIGHTS: {
					vd.offset = skin_stride;

					vd.format = RD::DATA_FORMAT_R16G16B16A16_UNORM;
					skin_stride += sizeof(int16_t) * 4;
				} break;
			}

			if (p_point_size_emulated) {
				vd.frequency = RD::VERTEX_FREQUENCY_INSTANCE;
			}
		}

		if (!(p_input_mask & (1ULL << i))) {
			continue; // Shader does not need this, skip it (but computing stride was important anyway)
		}

		attributes.push_back(vd);

		if (p_input_motion_vectors) {
			// Since the previous vertex, normal and tangent can't be part of the vertex format but they are required when
			// motion vectors are enabled, we opt to push a copy of the vertex attribute with a different location.
			switch (i) {
				case RSE::ARRAY_VERTEX: {
					vd.location = ATTRIBUTE_LOCATION_PREV_VERTEX;
				} break;
				case RSE::ARRAY_NORMAL: {
					vd.location = ATTRIBUTE_LOCATION_PREV_NORMAL;
				} break;
				case RSE::ARRAY_TANGENT: {
					vd.location = ATTRIBUTE_LOCATION_PREV_TANGENT;
				} break;
			}

			if (int(vd.location) != i) {
				attributes.push_back(vd);
			}
		}
	}

	// Update final stride.
	const uint32_t batched_stride = r_position_stride + normal_tangent_stride;
	for (int i = 0; i < attributes.size(); i++) {
		if (attributes[i].stride == 0) {
			// Default location.
			continue;
		}

		int loc = attributes[i].location;
		if (loc == RSE::ARRAY_VERTEX || loc == ATTRIBUTE_LOCATION_PREV_VERTEX) {
			attributes.write[i].stride = p_batched_interleaved ? batched_stride : r_position_stride;
		} else if ((loc < RSE::ARRAY_COLOR) || ((loc >= ATTRIBUTE_LOCATION_PREV_NORMAL) && (loc <= ATTRIBUTE_LOCATION_PREV_TANGENT))) {
			attributes.write[i].stride = p_batched_interleaved ? batched_stride : normal_tangent_stride;
		} else if (loc < RSE::ARRAY_BONES) {
			attributes.write[i].stride = attribute_stride;
		} else {
			attributes.write[i].stride = skin_stride;
		}
	}

	return RD::get_singleton()->vertex_format_create(attributes);
}

void MeshStorage::_mesh_surface_generate_version_for_input_mask(Mesh::Surface::Version &v, Mesh::Surface *s, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, MeshInstance::Surface *mis, uint32_t p_current_buffer, uint32_t p_previous_buffer, bool p_batched_interleaved) {
	uint32_t position_stride = 0;
	const bool use_interleaved = p_batched_interleaved;
	// Shared batch version: pool + replicated attribute buffer bound at offset 0,
	// slices addressed by the draw's base vertex. Per-instance fallback (bones/weights
	// attributes or oversized attribute data): interleaved pool layout but per-instance
	// pool buffer offset and no base vertex, so shared attribute/skin buffers stay indexed 0..N-1.
	const bool shared_batch_layout = p_batched_interleaved && mis == nullptr;
	const bool pool_instance_offset = p_batched_interleaved && mis != nullptr && mis->batch_slot != UINT32_MAX && !p_input_motion_vectors;
	v.vertex_format = _mesh_surface_generate_vertex_format(s->format, p_input_mask, mis != nullptr || use_interleaved, p_input_motion_vectors, p_point_size_emulated, position_stride, use_interleaved);

	Vector<RID> buffers;
	Vector<uint64_t> offsets;
	RID buffer;
	uint64_t offset = 0;
	for (int i = 0; i < RSE::ARRAY_INDEX; i++) {
		offset = 0;

		if (!(s->format & (1ULL << i))) {
			// Not supplied by surface, use default buffers.
			buffer = mesh_default_rd_buffers[i];
		} else {
			// Supplied by surface, use buffer.
			switch (i) {
				case RSE::ARRAY_VERTEX:
				case RSE::ARRAY_NORMAL:
					if (use_interleaved) {
						buffer = s->batch_pool_buffer;
						offset = pool_instance_offset ? uint64_t(mis->batch_slot) * s->batch_slice_bytes : 0;
					} else {
						offset = i == RSE::ARRAY_NORMAL ? position_stride * s->vertex_count : 0;
						buffer = mis != nullptr ? mis->vertex_buffer[p_current_buffer] : s->vertex_buffer;
					}
					break;
				case RSE::ARRAY_TANGENT:
					buffer = mesh_default_rd_buffers[i];
					break;
				case RSE::ARRAY_COLOR:
				case RSE::ARRAY_TEX_UV:
				case RSE::ARRAY_TEX_UV2:
				case RSE::ARRAY_CUSTOM0:
				case RSE::ARRAY_CUSTOM1:
				case RSE::ARRAY_CUSTOM2:
				case RSE::ARRAY_CUSTOM3:
					buffer = (shared_batch_layout && s->batch_attribute_buffer.is_valid()) ? s->batch_attribute_buffer : s->attribute_buffer;
					break;
				case RSE::ARRAY_BONES:
				case RSE::ARRAY_WEIGHTS:
					buffer = s->skin_buffer;
					break;
			}
		}

		if (!(p_input_mask & (1ULL << i))) {
			continue; // Shader does not need this, skip it (but computing stride was important anyway)
		}

		buffers.push_back(buffer);
		offsets.push_back(offset);

		if (p_input_motion_vectors) {
			// Push the buffer for motion vector inputs.
			if (i == RSE::ARRAY_VERTEX || i == RSE::ARRAY_NORMAL || i == RSE::ARRAY_TANGENT) {
				if (mis && !use_interleaved && buffer != mesh_default_rd_buffers[i]) {
					buffers.push_back(mis->vertex_buffer[p_previous_buffer]);
				} else {
					buffers.push_back(buffer);
				}

				offsets.push_back(offset);
			}
		}
	}

	v.input_mask = p_input_mask;
	v.current_buffer = p_current_buffer;
	v.previous_buffer = p_previous_buffer;
	v.input_motion_vectors = p_input_motion_vectors;
	v.point_size_emulated = p_point_size_emulated;
	v.vertex_array = RD::get_singleton()->vertex_array_create(p_point_size_emulated ? 0 : s->vertex_count, v.vertex_format, buffers, offsets);
}

void MeshStorage::_mesh_surface_get_batch_version(Mesh::Surface *s, uint64_t p_input_mask, bool p_input_motion_vectors, bool p_point_size_emulated, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format) {
	s->version_lock.lock();
	for (uint32_t i = 0; i < s->batch_version_count; i++) {
		const Mesh::Surface::BatchVersion &bv = s->batch_versions[i];
		if (bv.input_mask == p_input_mask && bv.input_motion_vectors == p_input_motion_vectors && bv.point_size_emulated == p_point_size_emulated) {
			r_vertex_format = bv.vertex_format;
			r_vertex_array_rd = bv.vertex_array;
			s->version_lock.unlock();
			return;
		}
	}

	uint32_t version = s->batch_version_count;
	s->batch_version_count++;
	s->batch_versions = (Mesh::Surface::BatchVersion *)memrealloc(s->batch_versions, sizeof(Mesh::Surface::BatchVersion) * s->batch_version_count);
	Mesh::Surface::Version v;
	_mesh_surface_generate_version_for_input_mask(v, s, p_input_mask, p_input_motion_vectors, p_point_size_emulated, nullptr, 0, 0, true);
	Mesh::Surface::BatchVersion &bv = s->batch_versions[version];
	bv.input_mask = p_input_mask;
	bv.input_motion_vectors = p_input_motion_vectors;
	bv.point_size_emulated = p_point_size_emulated;
	bv.vertex_format = v.vertex_format;
	bv.vertex_array = v.vertex_array;
	r_vertex_format = bv.vertex_format;
	r_vertex_array_rd = bv.vertex_array;
	s->version_lock.unlock();
}

/**
 * Returns the process-wide mesh surface cache generation counter.
 *
 * Purpose: Exposes the atomic counter bumped by every surface cache
 * invalidation so renderers can invalidate cached draw streams that hold
 * vertex-array RIDs.
 * Parameters: None.
 * Returns: Current monotonic global generation value.
 * Side effects: None.
 * Thread safety: Atomic relaxed load; callable from the render thread.
 * Performance: O(1).
 * Limitations: Global granularity; unrelated surface updates advance it too.
 */
uint64_t MeshStorage::mesh_surface_cache_generation_global() const {
	return s_surface_cache_generation.load(std::memory_order_relaxed);
}

void MeshStorage::_mesh_surface_release_batch_versions(Mesh::Surface *s) {
	s->cache_generation = s_surface_cache_generation.fetch_add(1, std::memory_order_relaxed);
	if (s->batch_versions == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < s->batch_version_count; i++) {
		if (s->batch_versions[i].vertex_array.is_valid()) {
			RD::get_singleton()->free_rid(s->batch_versions[i].vertex_array);
		}
	}
	memfree(s->batch_versions);
	s->batch_versions = nullptr;
	s->batch_version_count = 0;
}

////////////////// MULTIMESH

RID MeshStorage::_multimesh_allocate() {
	return multimesh_owner.allocate_rid();
}
void MeshStorage::_multimesh_initialize(RID p_rid) {
	multimesh_owner.initialize_rid(p_rid, MultiMesh());
}

void MeshStorage::_multimesh_free(RID p_rid) {
	// Remove from interpolator.
	_interpolation_data.notify_free_multimesh(p_rid);
	_update_dirty_multimeshes();
	multimesh_allocate_data(p_rid, 0, RSE::MULTIMESH_TRANSFORM_2D);
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_rid);
	multimesh->dependency.deleted_notify(p_rid);
	multimesh_owner.free(p_rid);
}

void MeshStorage::_multimesh_allocate_data(RID p_multimesh, int p_instances, RSE::MultimeshTransformFormat p_transform_format, bool p_use_colors, bool p_use_custom_data, bool p_use_indirect) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);

	if (multimesh->instances == p_instances && multimesh->xform_format == p_transform_format && multimesh->uses_colors == p_use_colors && multimesh->uses_custom_data == p_use_custom_data && multimesh->indirect == p_use_indirect) {
		return;
	}

	if (multimesh->buffer.is_valid()) {
		RD::get_singleton()->free_rid(multimesh->buffer);
		multimesh->buffer = RID();
		multimesh->uniform_set_2d = RID(); //cleared by dependency
		multimesh->uniform_set_3d = RID(); //cleared by dependency
	}

	if (multimesh->command_buffer.is_valid()) {
		RD::get_singleton()->free_rid(multimesh->command_buffer);
		multimesh->command_buffer = RID();
	}

	if (multimesh->data_cache_dirty_regions) {
		memdelete_arr(multimesh->data_cache_dirty_regions);
		multimesh->data_cache_dirty_regions = nullptr;
		multimesh->data_cache_dirty_region_count = 0;
	}

	if (multimesh->previous_data_cache_dirty_regions) {
		memdelete_arr(multimesh->previous_data_cache_dirty_regions);
		multimesh->previous_data_cache_dirty_regions = nullptr;
		multimesh->previous_data_cache_dirty_region_count = 0;
	}

	multimesh->instances = p_instances;
	multimesh->xform_format = p_transform_format;
	multimesh->uses_colors = p_use_colors;
	multimesh->color_offset_cache = p_transform_format == RSE::MULTIMESH_TRANSFORM_2D ? 8 : 12;
	multimesh->uses_custom_data = p_use_custom_data;
	multimesh->custom_data_offset_cache = multimesh->color_offset_cache + (p_use_colors ? 4 : 0);
	multimesh->stride_cache = multimesh->custom_data_offset_cache + (p_use_custom_data ? 4 : 0);
	multimesh->buffer_set = false;

	multimesh->indirect = p_use_indirect;

	if (p_use_indirect && multimesh->mesh.is_valid()) {
		_multimesh_create_indirect_command_buffer(multimesh);
	}

	//print_line("allocate, elements: " + itos(p_instances) + " 2D: " + itos(p_transform_format == RSE::MULTIMESH_TRANSFORM_2D) + " colors " + itos(multimesh->uses_colors) + " data " + itos(multimesh->uses_custom_data) + " stride " + itos(multimesh->stride_cache) + " total size " + itos(multimesh->stride_cache * multimesh->instances));
	multimesh->data_cache = Vector<float>();
	multimesh->aabb = AABB();
	multimesh->aabb_dirty = false;
	multimesh->visible_instances = MIN(multimesh->visible_instances, multimesh->instances);
	multimesh->motion_vectors_current_offset = 0;
	multimesh->motion_vectors_previous_offset = 0;
	multimesh->motion_vectors_last_change = -1;
	multimesh->motion_vectors_enabled = false;

	if (multimesh->instances) {
		uint32_t buffer_size = multimesh->instances * multimesh->stride_cache * sizeof(float);
		LocalVector<uint8_t> zeros;
		zeros.resize_initialized(buffer_size);
		multimesh->buffer = RD::get_singleton()->storage_buffer_create(buffer_size, zeros.span());
	}

	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MULTIMESH);
}

void MeshStorage::_multimesh_enable_motion_vectors(MultiMesh *multimesh) {
	if (multimesh->motion_vectors_enabled) {
		return;
	}

	multimesh->motion_vectors_enabled = true;

	multimesh->motion_vectors_current_offset = 0;
	multimesh->motion_vectors_previous_offset = 0;
	multimesh->motion_vectors_last_change = -1;

	if (!multimesh->data_cache.is_empty()) {
		multimesh->data_cache.append_array(multimesh->data_cache);
	}

	uint32_t buffer_size = multimesh->instances * multimesh->stride_cache * sizeof(float);
	uint32_t new_buffer_size = buffer_size * 2;
	RID new_buffer = RD::get_singleton()->storage_buffer_create(new_buffer_size);

	if (multimesh->buffer_set && multimesh->data_cache.is_empty()) {
		// If the buffer was set but there's no data cached in the CPU, we copy the buffer directly on the GPU.
		RD::get_singleton()->buffer_copy(multimesh->buffer, new_buffer, 0, 0, buffer_size);
		RD::get_singleton()->buffer_copy(multimesh->buffer, new_buffer, 0, buffer_size, buffer_size);
	} else if (!multimesh->data_cache.is_empty()) {
		// Simply upload the data cached in the CPU, which should already be doubled in size.
		ERR_FAIL_COND(multimesh->data_cache.size() * sizeof(float) != size_t(new_buffer_size));
		RD::get_singleton()->buffer_update(new_buffer, 0, new_buffer_size, multimesh->data_cache.ptr());
	}

	if (multimesh->buffer.is_valid()) {
		RD::get_singleton()->free_rid(multimesh->buffer);
	}

	multimesh->buffer = new_buffer;
	multimesh->uniform_set_3d = RID(); // Cleared by dependency.

	// Invalidate any references to the buffer that was released and the uniform set that was pointing to it.
	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MULTIMESH);
}

void MeshStorage::_multimesh_get_motion_vectors_offsets(RID p_multimesh, uint32_t &r_current_offset, uint32_t &r_prev_offset) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	r_current_offset = multimesh->motion_vectors_current_offset;
	if (!_multimesh_uses_motion_vectors(multimesh)) {
		multimesh->motion_vectors_previous_offset = multimesh->motion_vectors_current_offset;
	}
	r_prev_offset = multimesh->motion_vectors_previous_offset;
}

bool MeshStorage::_multimesh_uses_motion_vectors_offsets(RID p_multimesh) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, false);
	return _multimesh_uses_motion_vectors(multimesh);
}

int MeshStorage::_multimesh_get_instance_count(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, 0);
	return multimesh->instances;
}

void MeshStorage::_multimesh_set_mesh(RID p_multimesh, RID p_mesh) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	if (multimesh->mesh == p_mesh) {
		return;
	}
	multimesh->mesh = p_mesh;

	if (multimesh->indirect) {
		ERR_FAIL_COND(p_mesh.is_null());
		if (multimesh->command_buffer.is_valid()) {
			RD::get_singleton()->free_rid(multimesh->command_buffer);
			multimesh->command_buffer = RID();
		}
		_multimesh_create_indirect_command_buffer(multimesh);
	}

	if (multimesh->instances == 0) {
		return;
	}

	if (multimesh->data_cache.size()) {
		//we have a data cache, just mark it dirt
		_multimesh_mark_all_dirty(multimesh, false, true);
	} else if (multimesh->instances) {
		//need to re-create AABB unfortunately, calling this has a penalty
		if (multimesh->buffer_set) {
			Vector<uint8_t> buffer = RD::get_singleton()->buffer_get_data(multimesh->buffer);
			const uint8_t *r = buffer.ptr() + multimesh->motion_vectors_current_offset * multimesh->stride_cache * sizeof(float);
			const float *data = reinterpret_cast<const float *>(r);
			_multimesh_re_create_aabb(multimesh, data, multimesh->instances);
		}
	}

	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

#define MULTIMESH_DIRTY_REGION_SIZE 512

void MeshStorage::_multimesh_make_local(MultiMesh *multimesh) const {
	if (multimesh->data_cache.size() > 0) {
		return; //already local
	}

	// this means that the user wants to load/save individual elements,
	// for this, the data must reside on CPU, so just copy it there.
	uint32_t buffer_size = multimesh->instances * multimesh->stride_cache;
	if (multimesh->motion_vectors_enabled) {
		buffer_size *= 2;
	}
	multimesh->data_cache.resize(buffer_size);
	{
		float *w = multimesh->data_cache.ptrw();

		if (multimesh->buffer_set) {
			Vector<uint8_t> buffer = RD::get_singleton()->buffer_get_data(multimesh->buffer);
			{
				const uint8_t *r = buffer.ptr();
				memcpy(w, r, buffer.size());
			}
		} else {
			memset(w, 0, buffer_size * sizeof(float));
		}
	}
	uint32_t data_cache_dirty_region_count = Math::division_round_up(multimesh->instances, MULTIMESH_DIRTY_REGION_SIZE);
	multimesh->data_cache_dirty_regions = memnew_arr(bool, data_cache_dirty_region_count);
	memset(multimesh->data_cache_dirty_regions, 0, data_cache_dirty_region_count * sizeof(bool));
	multimesh->data_cache_dirty_region_count = 0;

	multimesh->previous_data_cache_dirty_regions = memnew_arr(bool, data_cache_dirty_region_count);
	memset(multimesh->previous_data_cache_dirty_regions, 0, data_cache_dirty_region_count * sizeof(bool));
	multimesh->previous_data_cache_dirty_region_count = 0;
}

void MeshStorage::_multimesh_update_motion_vectors_data_cache(MultiMesh *multimesh) {
	ERR_FAIL_COND(multimesh->data_cache.is_empty());

	if (!multimesh->motion_vectors_enabled) {
		return;
	}

	uint32_t frame = RSG::rasterizer->get_frame_number();
	if (multimesh->motion_vectors_last_change != frame) {
		multimesh->motion_vectors_previous_offset = multimesh->motion_vectors_current_offset;
		multimesh->motion_vectors_current_offset = multimesh->instances - multimesh->motion_vectors_current_offset;
		multimesh->motion_vectors_last_change = frame;

		if (multimesh->previous_data_cache_dirty_region_count > 0) {
			uint8_t *data = (uint8_t *)multimesh->data_cache.ptrw();
			uint32_t current_ofs = multimesh->motion_vectors_current_offset * multimesh->stride_cache * sizeof(float);
			uint32_t previous_ofs = multimesh->motion_vectors_previous_offset * multimesh->stride_cache * sizeof(float);
			uint32_t visible_instances = multimesh->visible_instances >= 0 ? multimesh->visible_instances : multimesh->instances;
			uint32_t visible_region_count = visible_instances == 0 ? 0 : Math::division_round_up(visible_instances, (uint32_t)MULTIMESH_DIRTY_REGION_SIZE);
			uint32_t region_size = multimesh->stride_cache * MULTIMESH_DIRTY_REGION_SIZE * sizeof(float);
			uint32_t size = multimesh->stride_cache * (uint32_t)multimesh->instances * (uint32_t)sizeof(float);
			for (uint32_t i = 0; i < visible_region_count; i++) {
				if (multimesh->previous_data_cache_dirty_regions[i]) {
					uint32_t offset = i * region_size;
					memcpy(data + current_ofs + offset, data + previous_ofs + offset, MIN(region_size, size - offset));
				}
			}
		}
	}
}

bool MeshStorage::_multimesh_uses_motion_vectors(MultiMesh *multimesh) {
	return (RSG::rasterizer->get_frame_number() - multimesh->motion_vectors_last_change) < 2;
}

void MeshStorage::_multimesh_mark_dirty(MultiMesh *multimesh, int p_index, bool p_aabb) {
	uint32_t region_index = p_index / MULTIMESH_DIRTY_REGION_SIZE;
#ifdef DEBUG_ENABLED
	uint32_t data_cache_dirty_region_count = Math::division_round_up(multimesh->instances, MULTIMESH_DIRTY_REGION_SIZE);
	ERR_FAIL_UNSIGNED_INDEX(region_index, data_cache_dirty_region_count); //bug
#endif
	if (!multimesh->data_cache_dirty_regions[region_index]) {
		multimesh->data_cache_dirty_regions[region_index] = true;
		multimesh->data_cache_dirty_region_count++;
	}

	if (p_aabb) {
		multimesh->aabb_dirty = true;
	}

	if (!multimesh->dirty) {
		multimesh->dirty_list = multimesh_dirty_list;
		multimesh_dirty_list = multimesh;
		multimesh->dirty = true;
	}
}

void MeshStorage::_multimesh_mark_all_dirty(MultiMesh *multimesh, bool p_data, bool p_aabb) {
	if (p_data) {
		uint32_t data_cache_dirty_region_count = Math::division_round_up(multimesh->instances, MULTIMESH_DIRTY_REGION_SIZE);

		for (uint32_t i = 0; i < data_cache_dirty_region_count; i++) {
			if (!multimesh->data_cache_dirty_regions[i]) {
				multimesh->data_cache_dirty_regions[i] = true;
				multimesh->data_cache_dirty_region_count++;
			}
		}
	}

	if (p_aabb) {
		multimesh->aabb_dirty = true;
	}

	if (!multimesh->dirty) {
		multimesh->dirty_list = multimesh_dirty_list;
		multimesh_dirty_list = multimesh;
		multimesh->dirty = true;
	}
}

void MeshStorage::_multimesh_re_create_aabb(MultiMesh *multimesh, const float *p_data, int p_instances) {
	ERR_FAIL_COND(multimesh->mesh.is_null());
	if (multimesh->custom_aabb != AABB()) {
		return;
	}
	AABB aabb;
	AABB mesh_aabb = mesh_get_aabb(multimesh->mesh);
	for (int i = 0; i < p_instances; i++) {
		const float *data = p_data + multimesh->stride_cache * i;
		Transform3D t;

		if (multimesh->xform_format == RSE::MULTIMESH_TRANSFORM_3D) {
			t.basis.rows[0][0] = data[0];
			t.basis.rows[0][1] = data[1];
			t.basis.rows[0][2] = data[2];
			t.origin.x = data[3];
			t.basis.rows[1][0] = data[4];
			t.basis.rows[1][1] = data[5];
			t.basis.rows[1][2] = data[6];
			t.origin.y = data[7];
			t.basis.rows[2][0] = data[8];
			t.basis.rows[2][1] = data[9];
			t.basis.rows[2][2] = data[10];
			t.origin.z = data[11];

		} else {
			t.basis.rows[0][0] = data[0];
			t.basis.rows[0][1] = data[1];
			t.origin.x = data[3];

			t.basis.rows[1][0] = data[4];
			t.basis.rows[1][1] = data[5];
			t.origin.y = data[7];
		}

		if (i == 0) {
			aabb = t.xform(mesh_aabb);
		} else {
			aabb.merge_with(t.xform(mesh_aabb));
		}
	}

	multimesh->aabb = aabb;
}

void MeshStorage::_multimesh_create_indirect_command_buffer(MultiMesh *multimesh) {
	ERR_FAIL_COND(!multimesh->indirect);
	ERR_FAIL_COND(multimesh->command_buffer.is_valid());
	Mesh *mesh = mesh_owner.get_or_null(multimesh->mesh);
	ERR_FAIL_NULL(mesh);
	if (mesh->surface_count == 0) {
		return;
	}
	Vector<uint8_t> new_vector;
	new_vector.resize_initialized(sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE * mesh->surface_count);

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		uint32_t count = mesh_surface_get_vertices_drawn_count(mesh->surfaces[i]);
		new_vector.set(i * sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE, static_cast<uint8_t>(count));
		new_vector.set(i * sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 1, static_cast<uint8_t>(count >> 8));
		new_vector.set(i * sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 2, static_cast<uint8_t>(count >> 16));
		new_vector.set(i * sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 3, static_cast<uint8_t>(count >> 24));
	}

	RID new_buffer = RD::get_singleton()->storage_buffer_create(sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE * mesh->surface_count, new_vector, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT);
	multimesh->command_buffer = new_buffer;
}

void MeshStorage::_multimesh_instance_set_transform(RID p_multimesh, int p_index, const Transform3D &p_transform) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(multimesh->xform_format != RSE::MULTIMESH_TRANSFORM_3D);

	_multimesh_make_local(multimesh);

	bool uses_motion_vectors = (RSG::viewport->get_num_viewports_with_motion_vectors() > 0) || (RendererCompositorStorage::get_singleton()->get_num_compositor_effects_with_motion_vectors() > 0);
	if (uses_motion_vectors) {
		_multimesh_enable_motion_vectors(multimesh);
	}

	_multimesh_update_motion_vectors_data_cache(multimesh);

	{
		float *w = multimesh->data_cache.ptrw();

		float *dataptr = w + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache;

		dataptr[0] = p_transform.basis.rows[0][0];
		dataptr[1] = p_transform.basis.rows[0][1];
		dataptr[2] = p_transform.basis.rows[0][2];
		dataptr[3] = p_transform.origin.x;
		dataptr[4] = p_transform.basis.rows[1][0];
		dataptr[5] = p_transform.basis.rows[1][1];
		dataptr[6] = p_transform.basis.rows[1][2];
		dataptr[7] = p_transform.origin.y;
		dataptr[8] = p_transform.basis.rows[2][0];
		dataptr[9] = p_transform.basis.rows[2][1];
		dataptr[10] = p_transform.basis.rows[2][2];
		dataptr[11] = p_transform.origin.z;
	}

	_multimesh_mark_dirty(multimesh, p_index, true);
}

void MeshStorage::_multimesh_instance_set_transform_2d(RID p_multimesh, int p_index, const Transform2D &p_transform) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(multimesh->xform_format != RSE::MULTIMESH_TRANSFORM_2D);

	_multimesh_make_local(multimesh);
	_multimesh_update_motion_vectors_data_cache(multimesh);

	{
		float *w = multimesh->data_cache.ptrw();

		float *dataptr = w + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache;

		dataptr[0] = p_transform.columns[0][0];
		dataptr[1] = p_transform.columns[1][0];
		dataptr[2] = 0;
		dataptr[3] = p_transform.columns[2][0];
		dataptr[4] = p_transform.columns[0][1];
		dataptr[5] = p_transform.columns[1][1];
		dataptr[6] = 0;
		dataptr[7] = p_transform.columns[2][1];
	}

	_multimesh_mark_dirty(multimesh, p_index, true);
}

void MeshStorage::_multimesh_instance_set_color(RID p_multimesh, int p_index, const Color &p_color) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(!multimesh->uses_colors);

	_multimesh_make_local(multimesh);
	_multimesh_update_motion_vectors_data_cache(multimesh);

	{
		float *w = multimesh->data_cache.ptrw();

		float *dataptr = w + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache + multimesh->color_offset_cache;

		dataptr[0] = p_color.r;
		dataptr[1] = p_color.g;
		dataptr[2] = p_color.b;
		dataptr[3] = p_color.a;
	}

	_multimesh_mark_dirty(multimesh, p_index, false);
}

void MeshStorage::_multimesh_instance_set_custom_data(RID p_multimesh, int p_index, const Color &p_color) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(!multimesh->uses_custom_data);

	_multimesh_make_local(multimesh);
	_multimesh_update_motion_vectors_data_cache(multimesh);

	{
		float *w = multimesh->data_cache.ptrw();

		float *dataptr = w + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache + multimesh->custom_data_offset_cache;

		dataptr[0] = p_color.r;
		dataptr[1] = p_color.g;
		dataptr[2] = p_color.b;
		dataptr[3] = p_color.a;
	}

	_multimesh_mark_dirty(multimesh, p_index, false);
}

RID MeshStorage::_multimesh_get_mesh(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, RID());

	return multimesh->mesh;
}

Dependency *MeshStorage::multimesh_get_dependency(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, nullptr);

	return &multimesh->dependency;
}

Transform3D MeshStorage::_multimesh_instance_get_transform(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Transform3D());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Transform3D());
	ERR_FAIL_COND_V(multimesh->xform_format != RSE::MULTIMESH_TRANSFORM_3D, Transform3D());

	_multimesh_make_local(multimesh);

	Transform3D t;
	{
		const float *r = multimesh->data_cache.ptr();

		const float *dataptr = r + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache;

		t.basis.rows[0][0] = dataptr[0];
		t.basis.rows[0][1] = dataptr[1];
		t.basis.rows[0][2] = dataptr[2];
		t.origin.x = dataptr[3];
		t.basis.rows[1][0] = dataptr[4];
		t.basis.rows[1][1] = dataptr[5];
		t.basis.rows[1][2] = dataptr[6];
		t.origin.y = dataptr[7];
		t.basis.rows[2][0] = dataptr[8];
		t.basis.rows[2][1] = dataptr[9];
		t.basis.rows[2][2] = dataptr[10];
		t.origin.z = dataptr[11];
	}

	return t;
}

Transform2D MeshStorage::_multimesh_instance_get_transform_2d(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Transform2D());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Transform2D());
	ERR_FAIL_COND_V(multimesh->xform_format != RSE::MULTIMESH_TRANSFORM_2D, Transform2D());

	_multimesh_make_local(multimesh);

	Transform2D t;
	{
		const float *r = multimesh->data_cache.ptr();

		const float *dataptr = r + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache;

		t.columns[0][0] = dataptr[0];
		t.columns[1][0] = dataptr[1];
		t.columns[2][0] = dataptr[3];
		t.columns[0][1] = dataptr[4];
		t.columns[1][1] = dataptr[5];
		t.columns[2][1] = dataptr[7];
	}

	return t;
}

Color MeshStorage::_multimesh_instance_get_color(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Color());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Color());
	ERR_FAIL_COND_V(!multimesh->uses_colors, Color());

	_multimesh_make_local(multimesh);

	Color c;
	{
		const float *r = multimesh->data_cache.ptr();

		const float *dataptr = r + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache + multimesh->color_offset_cache;

		c.r = dataptr[0];
		c.g = dataptr[1];
		c.b = dataptr[2];
		c.a = dataptr[3];
	}

	return c;
}

Color MeshStorage::_multimesh_instance_get_custom_data(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Color());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Color());
	ERR_FAIL_COND_V(!multimesh->uses_custom_data, Color());

	_multimesh_make_local(multimesh);

	Color c;
	{
		const float *r = multimesh->data_cache.ptr();

		const float *dataptr = r + (multimesh->motion_vectors_current_offset + p_index) * multimesh->stride_cache + multimesh->custom_data_offset_cache;

		c.r = dataptr[0];
		c.g = dataptr[1];
		c.b = dataptr[2];
		c.a = dataptr[3];
	}

	return c;
}

void MeshStorage::_multimesh_set_buffer(RID p_multimesh, const Vector<float> &p_buffer) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_COND(p_buffer.size() != (multimesh->instances * (int)multimesh->stride_cache));

	bool used_motion_vectors = multimesh->motion_vectors_enabled;
	bool uses_motion_vectors = (RSG::viewport->get_num_viewports_with_motion_vectors() > 0) || (RendererCompositorStorage::get_singleton()->get_num_compositor_effects_with_motion_vectors() > 0);
	if (uses_motion_vectors) {
		_multimesh_enable_motion_vectors(multimesh);
	}

	if (multimesh->motion_vectors_enabled) {
		uint32_t frame = RSG::rasterizer->get_frame_number();

		if (multimesh->motion_vectors_last_change != frame) {
			multimesh->motion_vectors_previous_offset = multimesh->motion_vectors_current_offset;
			multimesh->motion_vectors_current_offset = multimesh->instances - multimesh->motion_vectors_current_offset;
			multimesh->motion_vectors_last_change = frame;
		}
	}

	{
		const float *r = p_buffer.ptr();
		RD::get_singleton()->buffer_update(multimesh->buffer, multimesh->motion_vectors_current_offset * multimesh->stride_cache * sizeof(float), p_buffer.size() * sizeof(float), r);
		if (multimesh->motion_vectors_enabled && !used_motion_vectors) {
			// Motion vectors were just enabled, and the other half of the buffer will be empty.
			// Need to ensure that both halves are filled for correct operation.
			RD::get_singleton()->buffer_update(multimesh->buffer, multimesh->motion_vectors_previous_offset * multimesh->stride_cache * sizeof(float), p_buffer.size() * sizeof(float), r);
		}
		multimesh->buffer_set = true;
	}

	if (multimesh->data_cache.size()) {
		float *cache_data = multimesh->data_cache.ptrw();
		memcpy(cache_data + (multimesh->motion_vectors_current_offset * multimesh->stride_cache), p_buffer.ptr(), p_buffer.size() * sizeof(float));
		_multimesh_mark_all_dirty(multimesh, true, true); //update AABB
	} else if (multimesh->mesh.is_valid()) {
		//if we have a mesh set, we need to re-generate the AABB from the new data
		const float *data = p_buffer.ptr();

		if (multimesh->custom_aabb == AABB()) {
			_multimesh_re_create_aabb(multimesh, data, multimesh->instances);
			multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
		}
	}
}

RID MeshStorage::_multimesh_get_command_buffer_rd_rid(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, RID());
	return multimesh->command_buffer;
}

RID MeshStorage::_multimesh_get_buffer_rd_rid(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, RID());
	return multimesh->buffer;
}

Vector<float> MeshStorage::_multimesh_get_buffer(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Vector<float>());
	if (multimesh->buffer.is_null()) {
		return Vector<float>();
	} else {
		Vector<float> ret;
		ret.resize(multimesh->instances * multimesh->stride_cache);
		float *w = ret.ptrw();

		if (multimesh->data_cache.size()) {
			const uint8_t *r = (uint8_t *)multimesh->data_cache.ptr() + multimesh->motion_vectors_current_offset * multimesh->stride_cache * sizeof(float);
			memcpy(w, r, ret.size() * sizeof(float));
		} else {
			Vector<uint8_t> buffer = RD::get_singleton()->buffer_get_data(multimesh->buffer);
			const uint8_t *r = buffer.ptr() + multimesh->motion_vectors_current_offset * multimesh->stride_cache * sizeof(float);
			memcpy(w, r, ret.size() * sizeof(float));
		}
		return ret;
	}
}

void MeshStorage::_multimesh_set_visible_instances(RID p_multimesh, int p_visible) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_COND(p_visible < -1 || p_visible > multimesh->instances);
	if (multimesh->visible_instances == p_visible) {
		return;
	}

	if (multimesh->data_cache.size()) {
		// There is a data cache, but we may need to update some sections.
		_multimesh_mark_all_dirty(multimesh, false, true);
		int start = multimesh->visible_instances >= 0 ? multimesh->visible_instances : multimesh->instances;
		for (int i = start; i < p_visible; i++) {
			_multimesh_mark_dirty(multimesh, i, true);
		}
	}

	multimesh->visible_instances = p_visible;

	if (multimesh->indirect) { //we have to update the command buffer for the instance counts, in each stride this will be the second integer.
		Mesh *mesh = mesh_owner.get_or_null(multimesh->mesh);
		if (mesh != nullptr) {
			for (uint32_t i = 0; i < mesh->surface_count; i++) {
				RD::get_singleton()->buffer_update(multimesh->command_buffer, (i * sizeof(uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE) + sizeof(uint32_t), sizeof(uint32_t), &p_visible);
			}
		}
	}

	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES);
}

int MeshStorage::_multimesh_get_visible_instances(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, 0);
	return multimesh->visible_instances;
}

void MeshStorage::_multimesh_set_custom_aabb(RID p_multimesh, const AABB &p_aabb) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	multimesh->custom_aabb = p_aabb;
	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

AABB MeshStorage::_multimesh_get_custom_aabb(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, AABB());
	return multimesh->custom_aabb;
}

AABB MeshStorage::_multimesh_get_aabb(RID p_multimesh) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, AABB());
	if (multimesh->custom_aabb != AABB()) {
		return multimesh->custom_aabb;
	}

	if (multimesh->aabb_dirty) {
		_update_dirty_multimeshes();
	}
	return multimesh->aabb;
}

MeshStorage::MultiMeshInterpolator *MeshStorage::_multimesh_get_interpolator(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V_MSG(multimesh, nullptr, "Multimesh not found: " + itos(p_multimesh.get_id()));

	return &multimesh->interpolator;
}

void MeshStorage::_update_dirty_multimeshes() {
	while (multimesh_dirty_list) {
		MultiMesh *multimesh = multimesh_dirty_list;

		if (multimesh->data_cache.size()) { //may have been cleared, so only process if it exists

			uint32_t visible_instances = multimesh->visible_instances >= 0 ? multimesh->visible_instances : multimesh->instances;
			uint32_t buffer_offset = multimesh->motion_vectors_current_offset * multimesh->stride_cache;
			const float *data = multimesh->data_cache.ptr() + buffer_offset;

			uint32_t total_dirty_regions = multimesh->data_cache_dirty_region_count + multimesh->previous_data_cache_dirty_region_count;
			if (total_dirty_regions != 0) {
				uint32_t data_cache_dirty_region_count = Math::division_round_up(multimesh->instances, (int)MULTIMESH_DIRTY_REGION_SIZE);
				uint32_t visible_region_count = visible_instances == 0 ? 0 : Math::division_round_up(visible_instances, (uint32_t)MULTIMESH_DIRTY_REGION_SIZE);

				uint32_t region_size = multimesh->stride_cache * MULTIMESH_DIRTY_REGION_SIZE * sizeof(float);
				if (total_dirty_regions > 32 || total_dirty_regions > visible_region_count / 2) {
					//if there too many dirty regions, or represent the majority of regions, just copy all, else transfer cost piles up too much
					RD::get_singleton()->buffer_update(multimesh->buffer, buffer_offset * sizeof(float), MIN(visible_region_count * region_size, multimesh->instances * (uint32_t)multimesh->stride_cache * (uint32_t)sizeof(float)), data);
				} else {
					//not that many regions? update them all
					for (uint32_t i = 0; i < visible_region_count; i++) {
						if (multimesh->data_cache_dirty_regions[i] || multimesh->previous_data_cache_dirty_regions[i]) {
							uint32_t offset = i * region_size;
							uint32_t size = multimesh->stride_cache * (uint32_t)multimesh->instances * (uint32_t)sizeof(float);
							uint32_t region_start_index = multimesh->stride_cache * MULTIMESH_DIRTY_REGION_SIZE * i;
							RD::get_singleton()->buffer_update(multimesh->buffer, buffer_offset * sizeof(float) + offset, MIN(region_size, size - offset), &data[region_start_index]);
						}
					}
				}

				memcpy(multimesh->previous_data_cache_dirty_regions, multimesh->data_cache_dirty_regions, data_cache_dirty_region_count * sizeof(bool));
				memset(multimesh->data_cache_dirty_regions, 0, data_cache_dirty_region_count * sizeof(bool));

				multimesh->previous_data_cache_dirty_region_count = multimesh->data_cache_dirty_region_count;
				multimesh->data_cache_dirty_region_count = 0;
			}

			if (multimesh->aabb_dirty) {
				//aabb is dirty..
				multimesh->aabb_dirty = false;
				if (multimesh->custom_aabb == AABB()) {
					_multimesh_re_create_aabb(multimesh, data, visible_instances);
					multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
				}
			}
		}

		multimesh_dirty_list = multimesh->dirty_list;

		multimesh->dirty_list = nullptr;
		multimesh->dirty = false;
	}

	multimesh_dirty_list = nullptr;
}

/* SKELETON API */

RID MeshStorage::skeleton_allocate() {
	return skeleton_owner.allocate_rid();
}
void MeshStorage::skeleton_initialize(RID p_rid) {
	skeleton_owner.initialize_rid(p_rid, Skeleton());
}

void MeshStorage::skeleton_free(RID p_rid) {
	_update_dirty_skeletons();
	skeleton_allocate_data(p_rid, 0);
	GDR::animation_lod_unregister_skeleton(p_rid);
	Skeleton *skeleton = skeleton_owner.get_or_null(p_rid);
	skeleton->dependency.deleted_notify(p_rid);
	if (last_bone_skeleton_rid == p_rid) {
		last_bone_skeleton_rid = RID();
		last_bone_skeleton = nullptr;
	}
	if (animation_lod_last_touch_rid == p_rid) {
		animation_lod_last_touch_rid = RID();
		animation_lod_last_touch_skeleton = nullptr;
	}
	skeleton_owner.free(p_rid);
}

/**
 * See mesh_storage.h: begins one frame's animation LOD snapshot batch.
 * Purpose: Resets per-frame touch scratch without freeing retained capacity.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Advances publish frame stamp and clears touched vectors.
 * Thread safety: Render thread only.
 * Performance: O(1).
 * Limitations: Pair with skeleton_animation_lod_end_publish().
 */
void MeshStorage::skeleton_animation_lod_begin_publish() {
	animation_lod_publish_frame++;
	if (animation_lod_publish_frame == 0) {
		animation_lod_publish_frame = 1;
	}
	animation_lod_touched_slots.clear();
	animation_lod_touched_levels.clear();
}

/**
 * See mesh_storage.h: records one visible skinned skeleton's mesh LOD level.
 * Purpose: Accumulates the highest-detail (minimum) mesh LOD level across all
 * visible instances/surfaces touching a skeleton this publish frame.
 * Parameters: p_skeleton - renderer skeleton RID; p_lod_level - selected mesh
 * LOD index (0 = base/highest detail).
 * Returns: Nothing.
 * Side effects: Updates Skeleton touch fields, the frame batch vectors and the
 * last-touched skeleton cache.
 * Thread safety: Render thread only.
 * Performance: One cached pointer check; a RID lookup only when the skeleton
 * changes between consecutive mesh parts; O(1) subsequent updates.
 * Limitations: Invalid skeleton RIDs are ignored; level clamps to uint8.
 */
void MeshStorage::skeleton_animation_lod_touch(RID p_skeleton, uint32_t p_lod_level) {
	if (!p_skeleton.is_valid()) {
		return;
	}
	Skeleton *skeleton = nullptr;
	if (p_skeleton == animation_lod_last_touch_rid && animation_lod_last_touch_skeleton != nullptr) {
		skeleton = animation_lod_last_touch_skeleton;
	} else {
		skeleton = skeleton_owner.get_or_null(p_skeleton);
		animation_lod_last_touch_rid = skeleton != nullptr ? p_skeleton : RID();
		animation_lod_last_touch_skeleton = skeleton;
	}
	if (skeleton == nullptr) {
		return;
	}
	if (skeleton->animation_lod_slot == UINT32_MAX) {
		skeleton->animation_lod_slot = GDR::animation_lod_get_or_create_slot(p_skeleton);
		if (skeleton->animation_lod_slot == UINT32_MAX) {
			return;
		}
	}
	const uint32_t slot = skeleton->animation_lod_slot;
	const uint8_t level = uint8_t(MIN(p_lod_level, uint32_t(255)));
	if (skeleton->animation_lod_publish_frame != animation_lod_publish_frame) {
		skeleton->animation_lod_publish_frame = animation_lod_publish_frame;
		skeleton->animation_lod_level = level;
		skeleton->animation_lod_touched_index = animation_lod_touched_slots.size();
		animation_lod_touched_slots.push_back(slot);
		animation_lod_touched_levels.push_back(level);
		return;
	}
	if (level < skeleton->animation_lod_level) {
		skeleton->animation_lod_level = level;
		if (skeleton->animation_lod_touched_index < animation_lod_touched_levels.size()) {
			animation_lod_touched_levels[skeleton->animation_lod_touched_index] = level;
		}
	}
}

/**
 * See mesh_storage.h: publishes the accumulated animation LOD batch to GDR.
 * Purpose: Hands visible skeleton/LOD levels to the scheduler snapshot and
 * advances the epoch so untouched known skeletons read as off-screen.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: GDR snapshot map update under lock; clears batch vectors.
 * Thread safety: Render thread only.
 * Performance: O(touched skeletons) hash updates once per main fill.
 * Limitations: Must follow begin/touch calls.
 */
void MeshStorage::skeleton_animation_lod_end_publish() {
	const uint32_t count = animation_lod_touched_slots.size();
	GDR::animation_lod_publish_snapshot(
			count > 0 ? animation_lod_touched_slots.ptr() : nullptr,
			count > 0 ? animation_lod_touched_levels.ptr() : nullptr,
			count,
			RSG::rasterizer->get_frame_number());
	animation_lod_touched_slots.clear();
	animation_lod_touched_levels.clear();
}

void MeshStorage::_skeleton_make_dirty(Skeleton *skeleton) {
	if (!skeleton->dirty) {
		skeleton->dirty = true;
		skeleton->dirty_list = skeleton_dirty_list;
		skeleton_dirty_list = skeleton;
	}
}

void MeshStorage::skeleton_allocate_data(RID p_skeleton, int p_bones, bool p_2d_skeleton) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_COND(p_bones < 0);

	if (skeleton->size == p_bones && skeleton->use_2d == p_2d_skeleton) {
		return;
	}

	skeleton->size = p_bones;
	skeleton->use_2d = p_2d_skeleton;
	skeleton->uniform_set_3d = RID();

	if (skeleton->buffer.is_valid()) {
		RD::get_singleton()->free_rid(skeleton->buffer);
		skeleton->buffer = RID();
		skeleton->data.clear();
		skeleton->uniform_set_mi = RID();
	}

	// Return the old atlas slot before taking a new one. This runs on the resize path
	// and on the p_bones == 0 path that `skeleton_free()` uses, which is the one that
	// used to leak (RL-011).
	_skeleton_atlas_release(skeleton);
	skeleton_atlas_layout_generation++;

	if (skeleton->size) {
		uint32_t float_count = skeleton->size * (skeleton->use_2d ? 8 : 12);

		if (use_skeleton_atlas) {
			// Atlas offset is in vec4 units (4 floats per vec4). The atlas CPU
			// mirror is the authoritative storage in atlas mode; zero the new slot
			// so a freshly allocated skeleton uploads zeroes until first write.
			skeleton->atlas_offset = _skeleton_atlas_alloc(float_count) / 4;
			skeleton->atlas_alloc_size = float_count;
			memset(skeleton_atlas_data.ptr() + skeleton->atlas_offset * 4, 0, float_count * sizeof(float));
		} else {
			skeleton->data.resize(float_count);
			memset(skeleton->data.ptr(), 0, float_count * sizeof(float));
			skeleton->buffer = RD::get_singleton()->storage_buffer_create(float_count * sizeof(float));
			{
				Vector<RD::Uniform> uniforms;
				{
					RD::Uniform u;
					u.binding = 0;
					u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
					u.append_id(skeleton->buffer);
					uniforms.push_back(u);
				}
				skeleton->uniform_set_mi = RD::get_singleton()->uniform_set_create(uniforms, skeleton_shader.version_shader[0], SkeletonShader::UNIFORM_SET_SKELETON);
			}
		}

		_skeleton_make_dirty(skeleton);
	}

	skeleton->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_SKELETON_DATA);
}

int MeshStorage::skeleton_get_bone_count(RID p_skeleton) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL_V(skeleton, 0);

	return skeleton->size;
}

void MeshStorage::skeleton_bone_set_transform(RID p_skeleton, int p_bone, const Transform3D &p_transform) {
	Skeleton *skeleton;
	if (last_bone_skeleton_rid == p_skeleton && last_bone_skeleton != nullptr) {
		skeleton = last_bone_skeleton;
	} else {
		skeleton = skeleton_owner.get_or_null(p_skeleton);
		last_bone_skeleton_rid = skeleton ? p_skeleton : RID();
		last_bone_skeleton = skeleton;
	}

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_INDEX(p_bone, skeleton->size);
	ERR_FAIL_COND(skeleton->use_2d);

	float *dataptr = skeleton_data_ptr(skeleton) + p_bone * 12;
	skeleton->gpu_animated = false;

	dataptr[0] = p_transform.basis.rows[0][0];
	dataptr[1] = p_transform.basis.rows[0][1];
	dataptr[2] = p_transform.basis.rows[0][2];
	dataptr[3] = p_transform.origin.x;
	dataptr[4] = p_transform.basis.rows[1][0];
	dataptr[5] = p_transform.basis.rows[1][1];
	dataptr[6] = p_transform.basis.rows[1][2];
	dataptr[7] = p_transform.origin.y;
	dataptr[8] = p_transform.basis.rows[2][0];
	dataptr[9] = p_transform.basis.rows[2][1];
	dataptr[10] = p_transform.basis.rows[2][2];
	dataptr[11] = p_transform.origin.z;

	_skeleton_make_dirty(skeleton);
}

void MeshStorage::skeleton_bone_set_transforms(RID p_skeleton, const Vector<Transform3D> &p_transforms) {
	GodotProfileZone("MeshStorage::skeleton_bone_set_transforms");
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_COND(skeleton->use_2d);

	const int count = MIN(p_transforms.size(), skeleton->size);
	ERR_FAIL_COND_MSG(p_transforms.size() > skeleton->size, "Skeleton bone transform count exceeds the allocated skeleton size.");

	const Transform3D *src = p_transforms.ptr();
	float *dataptr = skeleton_data_ptr(skeleton);
	skeleton->gpu_animated = false;
	for (int i = 0; i < count; i++) {
		const Transform3D &p_transform = src[i];
		float *bone_data = dataptr + i * 12;
		bone_data[0] = p_transform.basis.rows[0][0];
		bone_data[1] = p_transform.basis.rows[0][1];
		bone_data[2] = p_transform.basis.rows[0][2];
		bone_data[3] = p_transform.origin.x;
		bone_data[4] = p_transform.basis.rows[1][0];
		bone_data[5] = p_transform.basis.rows[1][1];
		bone_data[6] = p_transform.basis.rows[1][2];
		bone_data[7] = p_transform.origin.y;
		bone_data[8] = p_transform.basis.rows[2][0];
		bone_data[9] = p_transform.basis.rows[2][1];
		bone_data[10] = p_transform.basis.rows[2][2];
		bone_data[11] = p_transform.origin.z;
	}

	if (count > 0) {
		_skeleton_make_dirty(skeleton);
	}
}

Transform3D MeshStorage::skeleton_bone_get_transform(RID p_skeleton, int p_bone) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL_V(skeleton, Transform3D());
	ERR_FAIL_INDEX_V(p_bone, skeleton->size, Transform3D());
	ERR_FAIL_COND_V(skeleton->use_2d, Transform3D());

	const float *dataptr = skeleton_data_ptr(skeleton) + p_bone * 12;

	Transform3D t;

	t.basis.rows[0][0] = dataptr[0];
	t.basis.rows[0][1] = dataptr[1];
	t.basis.rows[0][2] = dataptr[2];
	t.origin.x = dataptr[3];
	t.basis.rows[1][0] = dataptr[4];
	t.basis.rows[1][1] = dataptr[5];
	t.basis.rows[1][2] = dataptr[6];
	t.origin.y = dataptr[7];
	t.basis.rows[2][0] = dataptr[8];
	t.basis.rows[2][1] = dataptr[9];
	t.basis.rows[2][2] = dataptr[10];
	t.origin.z = dataptr[11];

	return t;
}

void MeshStorage::skeleton_bone_set_transform_2d(RID p_skeleton, int p_bone, const Transform2D &p_transform) {
	Skeleton *skeleton;
	if (last_bone_skeleton_rid == p_skeleton && last_bone_skeleton != nullptr) {
		skeleton = last_bone_skeleton;
	} else {
		skeleton = skeleton_owner.get_or_null(p_skeleton);
		last_bone_skeleton_rid = skeleton ? p_skeleton : RID();
		last_bone_skeleton = skeleton;
	}

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_INDEX(p_bone, skeleton->size);
	ERR_FAIL_COND(!skeleton->use_2d);
	float *dataptr = skeleton_data_ptr(skeleton) + p_bone * 8;

	dataptr[0] = p_transform.columns[0][0];
	dataptr[1] = p_transform.columns[1][0];
	dataptr[2] = 0;
	dataptr[3] = p_transform.columns[2][0];
	dataptr[4] = p_transform.columns[0][1];
	dataptr[5] = p_transform.columns[1][1];
	dataptr[6] = 0;
	dataptr[7] = p_transform.columns[2][1];

	_skeleton_make_dirty(skeleton);
}

Transform2D MeshStorage::skeleton_bone_get_transform_2d(RID p_skeleton, int p_bone) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL_V(skeleton, Transform2D());
	ERR_FAIL_INDEX_V(p_bone, skeleton->size, Transform2D());
	ERR_FAIL_COND_V(!skeleton->use_2d, Transform2D());

	const float *dataptr = skeleton_data_ptr(skeleton) + p_bone * 8;

	Transform2D t;
	t.columns[0][0] = dataptr[0];
	t.columns[1][0] = dataptr[1];
	t.columns[2][0] = dataptr[3];
	t.columns[0][1] = dataptr[4];
	t.columns[1][1] = dataptr[5];
	t.columns[2][1] = dataptr[7];

	return t;
}

void MeshStorage::skeleton_set_base_transform_2d(RID p_skeleton, const Transform2D &p_base_transform) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_COND(!skeleton->use_2d);

	skeleton->base_transform_2d = p_base_transform;
}

/**
 * Ensures one GPU animation storage buffer is large enough.
 *
 * Purpose: Grows a persistent storage buffer to a power-of-two capacity and
 * invalidates the cached animation uniform set when its RID changes.
 * Parameters: r_buffer - buffer RID to create/grow; r_capacity - current
 * capacity in elements; p_required - required element count; p_stride - bytes
 * per element.
 * Returns: Nothing.
 * Side effects: May free/recreate the buffer and clear the uniform set RID.
 * Thread safety: Render-thread only.
 * Performance: Early-out when capacity suffices.
 * Limitations: Callers must upload the CPU mirror after growing.
 */
void MeshStorage::_gdr_anim_ensure_buffer(RID &r_buffer, uint32_t &r_capacity, uint32_t p_required, uint32_t p_stride) {
	if (p_required <= r_capacity) {
		return;
	}
	uint32_t new_capacity = r_capacity ? r_capacity : 64u;
	while (new_capacity < p_required) {
		new_capacity *= 2u;
	}
	if (gdr_animation_uniform_set.is_valid()) {
		if (RD::get_singleton()->uniform_set_is_valid(gdr_animation_uniform_set)) {
			RD::get_singleton()->free_rid(gdr_animation_uniform_set);
		}
		gdr_animation_uniform_set = RID();
	}
	if (r_buffer.is_valid()) {
		RD::get_singleton()->free_rid(r_buffer);
	}
	r_buffer = RD::get_singleton()->storage_buffer_create(new_capacity * p_stride);
	r_capacity = new_capacity;
}

/**
 * Returns the cached GPU animation compute uniform set.
 *
 * Purpose: Builds or reuses the set binding all animation buffers, the current
 * skeleton atlas buffer and its global-pose mirror.
 * Parameters: None.
 * Returns: Valid uniform set RID, or invalid when required buffers are missing.
 * Side effects: May free/recreate the cached set.
 * Thread safety: Render-thread only.
 * Performance: O(1) cache hit while buffer RIDs are stable.
 * Limitations: Requires all animation buffers plus atlas and global buffers.
 */
RID MeshStorage::_gdr_anim_get_uniform_set() {
	// Ensure all persistent bindings exist even when the first queued animation is
	// VAT-only (no legacy GDR clip buffers have been created yet).
	auto ensure_buffer = [&](RID &r_buffer, uint32_t &r_capacity, uint32_t p_stride) {
		if (!r_buffer.is_valid()) {
			_gdr_anim_ensure_buffer(r_buffer, r_capacity, 1u, p_stride);
		}
	};
	ensure_buffer(gdr_anim_instance_info_buffer, gdr_anim_instance_info_capacity, sizeof(GdrAnimInstanceInfo));
	ensure_buffer(gdr_anim_setup_int_buffer, gdr_anim_setup_int_capacity, sizeof(uint32_t));
	ensure_buffer(gdr_anim_setup_float_buffer, gdr_anim_setup_float_capacity, sizeof(float));
	ensure_buffer(gdr_anim_clip_info_buffer, gdr_anim_clip_info_capacity, sizeof(GdrAnimClipInfo));
	ensure_buffer(gdr_anim_clip_header_buffer, gdr_anim_clip_header_capacity, sizeof(uint32_t));
	ensure_buffer(gdr_anim_clip_key_buffer, gdr_anim_clip_key_capacity, sizeof(float));
	ensure_buffer(gdr_anim_batch_item_buffer, gdr_anim_batch_item_capacity, sizeof(GdrAnimBatchItem));
	ensure_buffer(gdr_vat_clip_info_buffer, gdr_vat_clip_info_capacity, sizeof(GdrVatClipInfo));
	ensure_buffer(gdr_vat_texel_buffer, gdr_vat_texel_capacity, sizeof(float));
	if (gdr_animation_uniform_set.is_valid() &&
			gdr_animation_uniform_atlas == skeleton_atlas_buffer &&
			gdr_animation_uniform_global == skeleton_global_buffer &&
			gdr_animation_uniform_vat_clips == gdr_vat_clip_info_buffer &&
			gdr_animation_uniform_vat_texels == gdr_vat_texel_buffer &&
			RD::get_singleton()->uniform_set_is_valid(gdr_animation_uniform_set)) {
		return gdr_animation_uniform_set;
	}
	if (!skeleton_atlas_buffer.is_valid() || !skeleton_global_buffer.is_valid()) {
		return RID();
	}
	if (gdr_animation_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_animation_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_animation_uniform_set);
	}
	Vector<RD::Uniform> uniforms;
	auto add_uniform = [&](uint32_t p_binding, RID p_rid) {
		RD::Uniform u;
		u.binding = p_binding;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_rid);
		uniforms.push_back(u);
	};
	add_uniform(0, gdr_anim_instance_info_buffer);
	add_uniform(1, gdr_anim_setup_int_buffer);
	add_uniform(2, gdr_anim_setup_float_buffer);
	add_uniform(3, gdr_anim_clip_info_buffer);
	add_uniform(4, gdr_anim_clip_header_buffer);
	add_uniform(5, gdr_anim_clip_key_buffer);
	add_uniform(6, gdr_anim_batch_item_buffer);
	add_uniform(7, skeleton_atlas_buffer);
	add_uniform(8, skeleton_global_buffer);
	add_uniform(9, gdr_vat_clip_info_buffer);
	add_uniform(10, gdr_vat_texel_buffer);
	const RID shader = gdr_animation_shader.version_get_shader(gdr_animation_shader_version, 0);
	gdr_animation_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);
	gdr_animation_uniform_atlas = skeleton_atlas_buffer;
	gdr_animation_uniform_global = skeleton_global_buffer;
	gdr_animation_uniform_vat_clips = gdr_vat_clip_info_buffer;
	gdr_animation_uniform_vat_texels = gdr_vat_texel_buffer;
	return gdr_animation_uniform_set;
}

/**
 * Uploads dirty GPU animation buffers before dispatch.
 *
 * Purpose: Pushes instance setup arrays, clip tables and per-frame batch items
 * to the GPU; clip tables are rebuilt from live clips when any clip changes.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Calls buffer_update on dirty buffers and clears dirty flags.
 * Thread safety: Render-thread only.
 * Performance: Full-buffer uploads only on setup/clip changes; batch items are
 * uploaded per evaluation batch by the caller.
 * Limitations: Requires CPU mirror vectors to match the buffer element layouts.
 */
void MeshStorage::_gdr_anim_upload_buffers() {
	if (gdr_anim_clip_buffers_dirty) {
		gdr_anim_clip_headers.clear();
		gdr_anim_clip_keys.clear();
		const LocalVector<RID> clips = gdr_anim_clip_owner.get_owned_list();
		for (uint32_t i = 0; i < clips.size(); i++) {
			GdrAnimClip *clip = gdr_anim_clip_owner.get_or_null(clips[i]);
			if (clip == nullptr || clip->info_index >= gdr_anim_clip_infos.size()) {
				continue;
			}
			GdrAnimClipInfo &info = gdr_anim_clip_infos[clip->info_index];
			info.header_offset = gdr_anim_clip_headers.size();
			info.key_offset = gdr_anim_clip_keys.size();
			info.track_count = clip->track_count;
			info.pad = 0;
			for (int h : clip->headers) {
				gdr_anim_clip_headers.push_back(uint32_t(h));
			}
			for (float k : clip->keys) {
				gdr_anim_clip_keys.push_back(k);
			}
		}
		if (!gdr_anim_clip_infos.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_clip_info_buffer, gdr_anim_clip_info_capacity, gdr_anim_clip_infos.size(), sizeof(GdrAnimClipInfo));
			RD::get_singleton()->buffer_update(gdr_anim_clip_info_buffer, 0, gdr_anim_clip_infos.size() * sizeof(GdrAnimClipInfo), gdr_anim_clip_infos.ptr());
		}
		if (!gdr_anim_clip_headers.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_clip_header_buffer, gdr_anim_clip_header_capacity, gdr_anim_clip_headers.size(), sizeof(uint32_t));
			RD::get_singleton()->buffer_update(gdr_anim_clip_header_buffer, 0, gdr_anim_clip_headers.size() * sizeof(uint32_t), gdr_anim_clip_headers.ptr());
		}
		if (!gdr_anim_clip_keys.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_clip_key_buffer, gdr_anim_clip_key_capacity, gdr_anim_clip_keys.size(), sizeof(float));
			RD::get_singleton()->buffer_update(gdr_anim_clip_key_buffer, 0, gdr_anim_clip_keys.size() * sizeof(float), gdr_anim_clip_keys.ptr());
		}
		gdr_anim_clip_buffers_dirty = false;
	}
	if (gdr_anim_instance_buffers_dirty) {
		if (!gdr_anim_instance_infos.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_instance_info_buffer, gdr_anim_instance_info_capacity, gdr_anim_instance_infos.size(), sizeof(GdrAnimInstanceInfo));
			RD::get_singleton()->buffer_update(gdr_anim_instance_info_buffer, 0, gdr_anim_instance_infos.size() * sizeof(GdrAnimInstanceInfo), gdr_anim_instance_infos.ptr());
		}
		if (!gdr_anim_setup_ints.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_setup_int_buffer, gdr_anim_setup_int_capacity, gdr_anim_setup_ints.size(), sizeof(uint32_t));
			RD::get_singleton()->buffer_update(gdr_anim_setup_int_buffer, 0, gdr_anim_setup_ints.size() * sizeof(uint32_t), gdr_anim_setup_ints.ptr());
		}
		if (!gdr_anim_setup_floats.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_anim_setup_float_buffer, gdr_anim_setup_float_capacity, gdr_anim_setup_floats.size(), sizeof(float));
			RD::get_singleton()->buffer_update(gdr_anim_setup_float_buffer, 0, gdr_anim_setup_floats.size() * sizeof(float), gdr_anim_setup_floats.ptr());
		}
		gdr_anim_instance_buffers_dirty = false;
	}
	if (gdr_vat_buffers_dirty) {
		if (!gdr_vat_clip_infos.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_vat_clip_info_buffer, gdr_vat_clip_info_capacity, gdr_vat_clip_infos.size(), sizeof(GdrVatClipInfo));
			RD::get_singleton()->buffer_update(gdr_vat_clip_info_buffer, 0, gdr_vat_clip_infos.size() * sizeof(GdrVatClipInfo), gdr_vat_clip_infos.ptr());
		}
		if (!gdr_vat_texels.is_empty()) {
			_gdr_anim_ensure_buffer(gdr_vat_texel_buffer, gdr_vat_texel_capacity, gdr_vat_texels.size(), sizeof(float));
			RD::get_singleton()->buffer_update(gdr_vat_texel_buffer, 0, gdr_vat_texels.size() * sizeof(float), gdr_vat_texels.ptr());
		}
		gdr_vat_buffers_dirty = false;
	}
}

/**
 * Allocates an animation clip RID.
 * Purpose: Implements RenderingServer RID creation split.
 * Parameters: None.
 * Returns: Uninitialized clip RID.
 * Side effects: Allocates a RID slot.
 * Thread safety: Caller thread; RID owner is thread-safe.
 * Performance: O(1).
 * Limitations: Must be followed by gdr_animation_clip_initialize().
 */
RID MeshStorage::bonevat_asset_allocate() {
	return gdr_vat_asset_owner.allocate_rid();
}

void MeshStorage::bonevat_asset_initialize(RID p_rid) {
	gdr_vat_asset_owner.initialize_rid(p_rid);
}

void MeshStorage::bonevat_asset_update(RID p_asset, int p_width, int p_height, const Vector<float> &p_texels, const Vector<int> &p_clip_row_offsets, const Vector<int> &p_clip_frame_counts, const Vector<float> &p_clip_sample_rates, const Vector<int> &p_clip_looping) {
	GdrVatAsset *asset = gdr_vat_asset_owner.get_or_null(p_asset);
	if (asset == nullptr) {
		return;
	}
	const int clip_count = p_clip_row_offsets.size();
	const bool valid = p_width > 0 && p_height > 0 && p_texels.size() == p_width * p_height * 4 &&
			clip_count > 0 && p_clip_frame_counts.size() == clip_count &&
			p_clip_sample_rates.size() == clip_count && p_clip_looping.size() == clip_count;
	if (!valid) {
		asset->valid = false;
		return;
	}
	const uint32_t texel_offset = gdr_vat_texels.size() / 4u;
	for (int i = 0; i < p_texels.size(); i++) {
		gdr_vat_texels.push_back(p_texels[i]);
	}
	asset->clip_base = gdr_vat_clip_infos.size();
	asset->clip_count = uint32_t(clip_count);
	for (int i = 0; i < clip_count; i++) {
		const bool clip_valid = p_clip_row_offsets[i] >= 0 && p_clip_frame_counts[i] > 0 &&
				p_clip_row_offsets[i] + p_clip_frame_counts[i] <= p_height && p_clip_sample_rates[i] > 0.0f;
		if (!clip_valid) {
			asset->valid = false;
			return;
		}
		GdrVatClipInfo info;
		info.texel_offset = texel_offset * 4u;
		info.width = uint32_t(p_width);
		info.height = uint32_t(p_height);
		info.row_offset = uint32_t(p_clip_row_offsets[i]);
		info.frame_count = uint32_t(p_clip_frame_counts[i]);
		info.sample_rate = p_clip_sample_rates[i];
		info.looping = p_clip_looping[i] != 0 ? 1u : 0u;
		info.pad = 0;
		gdr_vat_clip_infos.push_back(info);
	}
	asset->valid = true;
	gdr_vat_buffers_dirty = true;
}

void MeshStorage::bonevat_animation_instance_setup(RID p_instance, RID p_asset, int p_clip_index, int p_bone_count, const Vector<int> &p_parents, const Vector<float> &p_rest_pose, RID p_skeleton, const Vector<float> &p_bind_pose) {
	GdrAnimInstance *instance = gdr_anim_instance_owner.get_or_null(p_instance);
	GdrVatAsset *asset = gdr_vat_asset_owner.get_or_null(p_asset);
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	if (instance == nullptr || asset == nullptr || !asset->valid || skeleton == nullptr) {
		return;
	}
	if (instance->valid && instance->info_index < gdr_anim_instance_infos.size()) {
		// Reset the cached attachment mask on the old info record so a
		// re-setup instance cannot leave a stale per-frame pose writer active.
		gdr_anim_instance_infos[instance->info_index].attachment_mask_lo = 0;
		gdr_anim_instance_infos[instance->info_index].attachment_mask_hi = 0;
		gdr_anim_instance_buffers_dirty = true;
	}
	instance->valid = false;
	instance->attachment_bone_mask = 0;
	if (!use_skeleton_atlas || skeleton->use_2d || skeleton->size <= 0 ||
			p_clip_index < 0 || uint32_t(p_clip_index) >= asset->clip_count ||
			p_bone_count <= 0 || uint32_t(p_bone_count) > GDR::ANIMATION_MAX_BONES ||
			p_parents.size() != p_bone_count || p_rest_pose.size() != p_bone_count * 10 ||
			p_bind_pose.size() != p_bone_count * 12) {
		instance->valid = false;
		return;
	}
	const uint32_t bone_count = uint32_t(p_bone_count);
	GdrAnimInstanceInfo info;
	info.parent_offset = gdr_anim_setup_ints.size();
	for (int i = 0; i < p_parents.size(); i++) {
		gdr_anim_setup_ints.push_back(uint32_t(p_parents[i]));
	}
	info.track_offset = 0;
	info.pose_offset = gdr_anim_setup_floats.size();
	for (int i = 0; i < p_rest_pose.size(); i++) {
		gdr_anim_setup_floats.push_back(p_rest_pose[i]);
	}
	info.bind_pose_offset = gdr_anim_setup_floats.size();
	for (int i = 0; i < p_bind_pose.size(); i++) {
		gdr_anim_setup_floats.push_back(p_bind_pose[i]);
	}
	info.clip_index = 0;
	info.bone_count = bone_count;
	info.atlas_offset = skeleton->atlas_offset;
	info.vat_clip_index = asset->clip_base + uint32_t(p_clip_index);
	info.attachment_mask_lo = 0;
	info.attachment_mask_hi = 0;
	instance->info_index = gdr_anim_instance_infos.size();
	instance->atlas_offset = skeleton->atlas_offset;
	instance->attachment_bone_mask = 0;
	instance->skeleton = p_skeleton;
	instance->valid = true;
	gdr_anim_instance_infos.push_back(info);
	gdr_anim_attachment_times.push_back(0.0f);
	gdr_anim_instance_buffers_dirty = true;
}

RID MeshStorage::gdr_animation_clip_allocate() {
	return gdr_anim_clip_owner.allocate_rid();
}

/**
 * Initializes an animation clip RID.
 * Purpose: Assigns a stable clip-info slot for a newly allocated clip.
 * Parameters: p_rid - clip RID from gdr_animation_clip_allocate().
 * Returns: Nothing.
 * Side effects: Initializes the owner slot and clip info index.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: None.
 */
void MeshStorage::gdr_animation_clip_initialize(RID p_rid) {
	gdr_anim_clip_owner.initialize_rid(p_rid);
	GdrAnimClip *clip = gdr_anim_clip_owner.get_or_null(p_rid);
	if (clip == nullptr) {
		return;
	}
	uint32_t index;
	if (!gdr_anim_clip_free_indices.is_empty()) {
		index = gdr_anim_clip_free_indices[gdr_anim_clip_free_indices.size() - 1];
		gdr_anim_clip_free_indices.resize(gdr_anim_clip_free_indices.size() - 1);
	} else {
		index = gdr_anim_clip_infos.size();
		gdr_anim_clip_infos.push_back(GdrAnimClipInfo());
	}
	clip->info_index = index;
	gdr_anim_clip_buffers_dirty = true;
}

/**
 * Updates an animation clip's GPU track headers and keys.
 * Purpose: Uploads the compact linear transform key tables used by the
 * animation compute shader. Shared across all mixers using the clip.
 * Parameters: p_clip - clip RID; p_track_count - number of tracks; p_headers -
 * 4 ints per track [kind, relative key offset, key count, pad]; p_keys - 5
 * floats per key [time, x, y, z, w].
 * Returns: Nothing.
 * Side effects: Replaces CPU clip arrays and marks clip buffers dirty.
 * Thread safety: Render-thread only.
 * Performance: Copies the clip once per change.
 * Limitations: Caller validates supported track types/interpolation.
 */
void MeshStorage::gdr_animation_clip_update(RID p_clip, int p_track_count, const Vector<int> &p_headers, const Vector<float> &p_keys) {
	GdrAnimClip *clip = gdr_anim_clip_owner.get_or_null(p_clip);
	if (clip == nullptr) {
		return;
	}
	clip->track_count = uint32_t(p_track_count);
	clip->headers.resize(p_headers.size());
	for (int i = 0; i < p_headers.size(); i++) {
		clip->headers[i] = p_headers[i];
	}
	clip->keys.resize(p_keys.size());
	for (int i = 0; i < p_keys.size(); i++) {
		clip->keys[i] = p_keys[i];
	}
	gdr_anim_clip_buffers_dirty = true;
}

/**
 * Allocates a GPU animation instance RID.
 * Purpose: Implements RenderingServer RID creation split.
 * Parameters: None.
 * Returns: Uninitialized instance RID.
 * Side effects: Allocates a RID slot.
 * Thread safety: Caller thread; RID owner is thread-safe.
 * Performance: O(1).
 * Limitations: Must be followed by gdr_animation_instance_initialize().
 */
RID MeshStorage::gdr_animation_instance_allocate() {
	return gdr_anim_instance_owner.allocate_rid();
}

/**
 * Initializes a GPU animation instance RID.
 * Purpose: Creates the owner slot for a skeleton animation instance.
 * Parameters: p_rid - instance RID from gdr_animation_instance_allocate().
 * Returns: Nothing.
 * Side effects: Initializes the owner record.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: None.
 */
void MeshStorage::gdr_animation_instance_initialize(RID p_rid) {
	gdr_anim_instance_owner.initialize_rid(p_rid);
}

/**
 * Sets up a skeleton's GPU animation instance data.
 * Purpose: Stores per-skeleton parent table, track mapping, initial pose and
 * skin bind pose for the GPU animation shader.
 * Parameters: p_instance - instance RID; p_clip - clip RID; p_bone_count -
 * skeleton bone count; p_parents - parent bone index per bone; p_track_ids -
 * 3 track ids per bone; p_init_pose - 10 pose floats per bone; p_skeleton -
 * renderer skeleton RID; p_bind_pose - 12 skin bind floats per bone.
 * Returns: Nothing.
 * Side effects: Appends setup arrays and instance info; marks instance buffers
 * dirty.
 * Thread safety: Render-thread only.
 * Performance: O(bone_count) copy; setup only on change.
 * Limitations: Requires skeleton atlas mode and <= ANIMATION_MAX_BONES bones.
 */
void MeshStorage::gdr_animation_instance_setup(RID p_instance, RID p_clip, int p_bone_count, const Vector<int> &p_parents, const Vector<int> &p_track_ids, const Vector<float> &p_init_pose, RID p_skeleton, const Vector<float> &p_bind_pose) {
	GdrAnimInstance *instance = gdr_anim_instance_owner.get_or_null(p_instance);
	GdrAnimClip *clip = gdr_anim_clip_owner.get_or_null(p_clip);
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	if (instance == nullptr || clip == nullptr || skeleton == nullptr) {
		return;
	}
	if (instance->valid && instance->info_index < gdr_anim_instance_infos.size()) {
		gdr_anim_instance_infos[instance->info_index].attachment_mask_lo = 0;
		gdr_anim_instance_infos[instance->info_index].attachment_mask_hi = 0;
		gdr_anim_instance_buffers_dirty = true;
	}
	instance->valid = false;
	instance->attachment_bone_mask = 0;
	if (!use_skeleton_atlas || skeleton->use_2d || skeleton->size <= 0 ||
			p_bone_count <= 0 || uint32_t(p_bone_count) > GDR::ANIMATION_MAX_BONES ||
			p_parents.size() != p_bone_count || p_track_ids.size() != p_bone_count * 3 ||
			p_init_pose.size() != p_bone_count * 10 || p_bind_pose.size() != p_bone_count * 12) {
		instance->valid = false;
		return;
	}
	const uint32_t bone_count = uint32_t(p_bone_count);
	GdrAnimInstanceInfo info;
	info.parent_offset = gdr_anim_setup_ints.size();
	for (int i = 0; i < p_parents.size(); i++) {
		gdr_anim_setup_ints.push_back(uint32_t(p_parents[i]));
	}
	info.track_offset = gdr_anim_setup_ints.size();
	for (int i = 0; i < p_track_ids.size(); i++) {
		gdr_anim_setup_ints.push_back(uint32_t(p_track_ids[i]));
	}
	info.pose_offset = gdr_anim_setup_floats.size();
	for (int i = 0; i < p_init_pose.size(); i++) {
		gdr_anim_setup_floats.push_back(p_init_pose[i]);
	}
	info.bind_pose_offset = gdr_anim_setup_floats.size();
	for (int i = 0; i < p_bind_pose.size(); i++) {
		gdr_anim_setup_floats.push_back(p_bind_pose[i]);
	}
	info.clip_index = clip->info_index;
	info.bone_count = bone_count;
	info.atlas_offset = skeleton->atlas_offset;
	info.vat_clip_index = UINT32_MAX;
	info.attachment_mask_lo = 0;
	info.attachment_mask_hi = 0;
	instance->info_index = gdr_anim_instance_infos.size();
	instance->atlas_offset = skeleton->atlas_offset;
	instance->attachment_bone_mask = 0;
	instance->skeleton = p_skeleton;
	instance->valid = true;
	gdr_anim_instance_infos.push_back(info);
	gdr_anim_attachment_times.push_back(0.0f);
	gdr_anim_instance_buffers_dirty = true;
}

/**
 * Evaluates a batch of GPU-animated skeletons.
 * Purpose: Uploads dirty animation tables and batch items, then dispatches one
 * compute pass writing skin transforms directly into the skeleton atlas.
 * Parameters: p_instances - animation instance RIDs; p_times - matching clip
 * times in seconds.
 * Returns: Nothing.
 * Side effects: Uploads buffers, marks each valid skeleton GPU-owned for the
 * dirty pass and records one compute dispatch; refreshes cached atlas offsets
 * only when the skeleton atlas layout generation changed.
 * Thread safety: Render-thread only.
 * Performance: One upload plus one dispatch per frame for all queued skeletons;
 * steady-state frames skip per-instance skeleton/atlas-offset validation.
 * Limitations: Invalid instances are skipped; requires atlas mode.
 */
void MeshStorage::gdr_animation_evaluate_batch(const Vector<RID> &p_instances, const Vector<float> &p_times) {
	gdr_anim_last_batch_count = 0;
	if (!use_skeleton_atlas || !skeleton_atlas_buffer.is_valid() || !gdr_animation_pipeline.is_valid()) {
		return;
	}
	const uint32_t count = MIN(uint32_t(p_instances.size()), uint32_t(p_times.size()));
	// Atlas offsets only change when the atlas layout generation changes
	// (allocation/release/resize). In steady state every valid setup instance
	// already stores its current atlas offset, so skip the per-skeleton lookup.
	const bool refresh_atlas_offsets = gdr_anim_last_atlas_layout_generation != skeleton_atlas_layout_generation;
	if (refresh_atlas_offsets) {
		gdr_anim_last_atlas_layout_generation = skeleton_atlas_layout_generation;
	}
	gdr_anim_batch_items.clear();
	gdr_anim_batch_items.reserve(count);
	for (uint32_t i = 0; i < count; i++) {
		GdrAnimInstance *instance = gdr_anim_instance_owner.get_or_null(p_instances[i]);
		if (instance == nullptr || !instance->valid || instance->info_index >= gdr_anim_instance_infos.size()) {
			continue;
		}
		// Mark the skeleton GPU-owned here in the same render-thread batch as
		// the animation dispatch. This replaces the per-skeleton
		// RenderingServer::skeleton_mark_gpu_animated() call from
		// Skeleton3D::update_skeleton() and queues the skeleton once for the
		// dirty pass that bumps its version for M4 batched skinning.
		Skeleton *skeleton = skeleton_owner.get_or_null(instance->skeleton);
		if (skeleton != nullptr) {
			skeleton->gpu_animated = true;
			_skeleton_make_dirty(skeleton);
		}
		if (refresh_atlas_offsets) {
			uint32_t atlas_offset = 0;
			if (skeleton_get_atlas_offset(instance->skeleton, atlas_offset) && atlas_offset != instance->atlas_offset) {
				instance->atlas_offset = atlas_offset;
				gdr_anim_instance_infos[instance->info_index].atlas_offset = atlas_offset;
				gdr_anim_instance_buffers_dirty = true;
			}
		}
		GdrAnimBatchItem item;
		item.instance_index = instance->info_index;
		item.output_offset = 0;
		item.time = p_times[i];
		item.pad = 0;
		gdr_anim_batch_items.push_back(item);
	}
	if (gdr_anim_batch_items.is_empty()) {
		return;
	}
	_gdr_anim_upload_buffers();
	_gdr_anim_ensure_buffer(gdr_anim_batch_item_buffer, gdr_anim_batch_item_capacity, gdr_anim_batch_items.size(), sizeof(GdrAnimBatchItem));
	RD::get_singleton()->buffer_update(gdr_anim_batch_item_buffer, 0, gdr_anim_batch_items.size() * sizeof(GdrAnimBatchItem), gdr_anim_batch_items.ptr());
	const RID uniform_set = _gdr_anim_get_uniform_set();
	if (!uniform_set.is_valid()) {
		return;
	}
	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_animation_pipeline);
	RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
	RD::get_singleton()->compute_list_dispatch(compute_list, gdr_anim_batch_items.size(), 1, 1);
	RD::get_singleton()->compute_list_end();
	gdr_anim_last_batch_count = gdr_anim_batch_items.size();
}

/**
 * Stores an animation instance's per-frame attachment bone mask.
 *
 * Purpose: Tells the lightweight VAT attachment pose pass which bones must be
 * recomputed every frame from the current VAT clip time, independently of the
 * full-skeleton animation LOD decision.
 * Parameters: p_instance - GPU animation instance RID; p_bone_mask - bit mask
 * of BoneAttachment bone indices (bits 0..63).
 * Returns: Nothing.
 * Side effects: Updates the CPU mirror and marks instance buffers dirty when
 * the mask changed.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Masks bits beyond 63 are unsupported (skeleton bone cap is 64).
 */
void MeshStorage::gdr_animation_instance_set_attachment_mask(RID p_instance, uint64_t p_bone_mask) {
	GdrAnimInstance *instance = gdr_anim_instance_owner.get_or_null(p_instance);
	if (instance == nullptr || !instance->valid || instance->info_index >= gdr_anim_instance_infos.size()) {
		return;
	}
	GdrAnimInstanceInfo &info = gdr_anim_instance_infos[instance->info_index];
	const uint32_t mask_lo = uint32_t(p_bone_mask & 0xFFFFFFFFu);
	const uint32_t mask_hi = uint32_t(p_bone_mask >> 32u);
	if (instance->attachment_bone_mask == p_bone_mask && info.attachment_mask_lo == mask_lo && info.attachment_mask_hi == mask_hi) {
		return;
	}
	instance->attachment_bone_mask = p_bone_mask;
	info.attachment_mask_lo = mask_lo;
	info.attachment_mask_hi = mask_hi;
	gdr_anim_instance_buffers_dirty = true;
}

/**
 * Returns the cached VAT attachment-pose compute uniform set.
 *
 * Purpose: Binds the animation setup arrays, VAT clip/texel buffers, skeleton
 * global-pose mirror and per-instance current clip times for the attachment
 * pose shader.
 * Parameters: None.
 * Returns: Valid uniform set RID, or invalid when required buffers are missing.
 * Side effects: May free/recreate the cached set.
 * Thread safety: Render-thread only.
 * Performance: O(1) cache hit while buffer RIDs are stable.
 * Limitations: Requires shared GPU animation setup/VAT buffers, the global
 * pose mirror, and the attachment time buffer.
 */
RID MeshStorage::_gdr_attachment_pose_get_uniform_set() {
	const RID instances = gdr_anim_instance_info_buffer;
	const RID setup_ints = gdr_anim_setup_int_buffer;
	const RID setup_floats = gdr_anim_setup_float_buffer;
	const RID vat_clips = gdr_vat_clip_info_buffer;
	const RID vat_texels = gdr_vat_texel_buffer;
	const RID global = skeleton_global_buffer;
	const RID times = gdr_anim_attachment_time_buffer;
	if (!instances.is_valid() || !setup_ints.is_valid() || !setup_floats.is_valid() ||
			!vat_clips.is_valid() || !vat_texels.is_valid() || !global.is_valid() || !times.is_valid()) {
		return RID();
	}
	if (gdr_attachment_pose_uniform_set.is_valid() &&
			gdr_attachment_pose_uniform_instances == instances &&
			gdr_attachment_pose_uniform_setup_ints == setup_ints &&
			gdr_attachment_pose_uniform_setup_floats == setup_floats &&
			gdr_attachment_pose_uniform_vat_clips == vat_clips &&
			gdr_attachment_pose_uniform_vat_texels == vat_texels &&
			gdr_attachment_pose_uniform_global == global &&
			gdr_attachment_pose_uniform_times == times &&
			RD::get_singleton()->uniform_set_is_valid(gdr_attachment_pose_uniform_set)) {
		return gdr_attachment_pose_uniform_set;
	}
	if (gdr_attachment_pose_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_attachment_pose_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_attachment_pose_uniform_set);
	}
	Vector<RD::Uniform> uniforms;
	auto add_uniform = [&](uint32_t p_binding, RID p_rid) {
		RD::Uniform u;
		u.binding = p_binding;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_rid);
		uniforms.push_back(u);
	};
	add_uniform(0, instances);
	add_uniform(1, setup_ints);
	add_uniform(2, setup_floats);
	add_uniform(3, vat_clips);
	add_uniform(4, vat_texels);
	add_uniform(5, global);
	add_uniform(6, times);
	const RID shader = gdr_attachment_pose_shader.version_get_shader(gdr_attachment_pose_shader_version, 0);
	gdr_attachment_pose_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);
	gdr_attachment_pose_uniform_instances = instances;
	gdr_attachment_pose_uniform_setup_ints = setup_ints;
	gdr_attachment_pose_uniform_setup_floats = setup_floats;
	gdr_attachment_pose_uniform_vat_clips = vat_clips;
	gdr_attachment_pose_uniform_vat_texels = vat_texels;
	gdr_attachment_pose_uniform_global = global;
	gdr_attachment_pose_uniform_times = times;
	return gdr_attachment_pose_uniform_set;
}

/**
 * Updates per-frame VAT attachment-bone poses for all supplied instances.
 *
 * Purpose: Writes current clip times into the renderer time table and
 * dispatches a lightweight compute pass that samples only BoneAttachment bone
 * chains from the VAT asset into the skeleton global-pose mirror. Keeps props
 * in lockstep with batched VAT avatars that render every frame even when the
 * regular animation-LOD scheduler skips full skeleton evaluation.
 * Parameters: p_instances - VAT animation instance RIDs; p_times - matching
 * clip times in seconds.
 * Returns: Nothing.
 * Side effects: Uploads instance masks and attachment times, dispatches one
 * compute pass, writes skeleton_global entries for masked attachment bones.
 * Thread safety: Render-thread only.
 * Performance: One buffer upload and one compute dispatch per frame; only
 * attachment bone chains are sampled.
 * Limitations: VAT instances only; instances without a registered attachment
 * mask are skipped.
 */
void MeshStorage::gdr_animation_update_vat_attachments(const Vector<RID> &p_instances, const Vector<float> &p_times) {
	if (!use_skeleton_atlas || !skeleton_global_buffer.is_valid() || !gdr_attachment_pose_pipeline.is_valid() || gdr_anim_instance_infos.is_empty()) {
		return;
	}
	const uint32_t count = MIN(uint32_t(p_instances.size()), uint32_t(p_times.size()));
	if (count == 0) {
		return;
	}
	_gdr_anim_upload_buffers();
	const uint32_t info_count = gdr_anim_instance_infos.size();
	if (gdr_anim_attachment_times.size() < info_count) {
		gdr_anim_attachment_times.resize(info_count);
		gdr_anim_attachment_times_dirty = true;
	}
	bool any_time_changed = false;
	uint32_t updated_instances = 0;
	for (uint32_t i = 0; i < count; i++) {
		GdrAnimInstance *instance = gdr_anim_instance_owner.get_or_null(p_instances[i]);
		if (instance == nullptr || !instance->valid || instance->info_index >= info_count) {
			continue;
		}
		if (instance->attachment_bone_mask == 0) {
			continue;
		}
		const uint32_t info_index = instance->info_index;
		updated_instances++;
		if (gdr_anim_attachment_times[info_index] != p_times[i]) {
			gdr_anim_attachment_times[info_index] = p_times[i];
			any_time_changed = true;
		}
	}
	if (!gdr_anim_attachment_times_dirty && !any_time_changed) {
		return;
	}
	_gdr_anim_ensure_buffer(gdr_anim_attachment_time_buffer, gdr_anim_attachment_time_capacity, info_count, sizeof(float));
	RD::get_singleton()->buffer_update(gdr_anim_attachment_time_buffer, 0, info_count * sizeof(float), gdr_anim_attachment_times.ptr());
	gdr_anim_attachment_times_dirty = false;
	const RID uniform_set = _gdr_attachment_pose_get_uniform_set();
	if (!uniform_set.is_valid()) {
		return;
	}
	struct AttachmentPoseParams {
		uint32_t count;
		uint32_t pad0;
		uint32_t pad1;
		uint32_t pad2;
	};
	AttachmentPoseParams params = { info_count, 0u, 0u, 0u };
	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_attachment_pose_pipeline);
	RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
	RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
	RD::get_singleton()->compute_list_dispatch_threads(compute_list, info_count, 1, 1);
	RD::get_singleton()->compute_list_end();
	GDR::record_vat_attachment_update(updated_instances);
}

/**
 * Marks a skeleton as GPU-animated for the dirty-skeleton pass.
 * Purpose: Lets MeshStorage bump the skeleton version and notify dependencies
 * without uploading the stale CPU atlas mirror.
 * Parameters: p_skeleton - renderer skeleton RID.
 * Returns: Nothing.
 * Side effects: Sets gpu_animated and queues the skeleton dirty.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Requires atlas mode.
 */
void MeshStorage::skeleton_mark_gpu_animated(RID p_skeleton) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	if (skeleton == nullptr) {
		return;
	}
	skeleton->gpu_animated = true;
	_skeleton_make_dirty(skeleton);
}

/**
 * Returns whether a skeleton is GPU-animated.
 * Purpose: Lets dirty-instance updates skip CPU AABB work for GPU-owned
 * skeletons.
 * Parameters: p_skeleton - renderer skeleton RID.
 * Returns: true when gpu_animated is set.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: False for invalid skeletons.
 */
bool MeshStorage::skeleton_is_gpu_animated(RID p_skeleton) const {
	const Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	return skeleton != nullptr && skeleton->gpu_animated;
}

/**
 * Returns a skeleton's atlas vec4 offset.
 * Purpose: Supplies GPU AABB computation with the skeleton atlas slot.
 * Parameters: p_skeleton - renderer skeleton RID; r_offset - output vec4 offset.
 * Returns: true when the skeleton has a live atlas slot.
 * Side effects: Writes r_offset on success.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Requires atlas mode and allocated data.
 */
bool MeshStorage::skeleton_get_atlas_offset(RID p_skeleton, uint32_t &r_offset) const {
	const Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	if (skeleton == nullptr || !use_skeleton_atlas || skeleton->atlas_alloc_size == 0) {
		return false;
	}
	r_offset = skeleton->atlas_offset;
	return true;
}

/**
 * Builds one surface's GPU AABB profile data.
 * Purpose: Mirrors mesh_get_aabb() active-bone/fallback rules so the GPU can
 * derive identical skinned local bounds.
 * Parameters: p_mesh - mesh RID; p_surface - surface index; r_mode - 0 for
 * bone entries or 1 for a static surface AABB; r_skeleton_to_mesh - transform
 * applied after unioning bone AABBs; r_static_aabb - static surface AABB for
 * mode 1; r_bone_indices / r_bone_aabbs - skeleton-space bone entries.
 * Returns: true when valid data was produced.
 * Side effects: Overwrites output parameters.
 * Thread safety: Render-thread only.
 * Performance: O(surface bone count); profile rebuild path only.
 * Limitations: Mirrors mesh_get_aabb() without custom AABB overrides.
 */
bool MeshStorage::mesh_build_gpu_aabb_surface(RID p_mesh, int p_surface, int &r_mode, Transform3D &r_skeleton_to_mesh, AABB &r_static_aabb, LocalVector<int> &r_bone_indices, LocalVector<AABB> &r_bone_aabbs) const {
	const Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	if (mesh == nullptr || p_surface < 0 || uint32_t(p_surface) >= mesh->surface_count) {
		return false;
	}
	const Mesh::Surface &surface = *mesh->surfaces[p_surface];
	r_bone_indices.clear();
	r_bone_aabbs.clear();
	r_skeleton_to_mesh = Transform3D();
	r_static_aabb = AABB();
	if ((surface.format & RSE::ARRAY_FORMAT_BONES) && surface.bone_aabbs.size()) {
		const int bs = surface.bone_aabbs.size();
		if (!surface.active_bone_indices.is_empty()) {
			r_mode = 0;
			r_skeleton_to_mesh = surface.skeleton_to_mesh_xform;
			const int count = surface.active_bone_indices.size();
			for (int k = 0; k < count; k++) {
				r_bone_indices.push_back(surface.active_bone_indices[k]);
				r_bone_aabbs.push_back(surface.active_bone_aabbs_skeleton_space[k]);
			}
			return true;
		}
		const bool use_precomputed = surface.bone_aabbs_skeleton_space.size() == bs;
		r_skeleton_to_mesh = use_precomputed ? surface.skeleton_to_mesh_xform : surface.mesh_to_skeleton_xform.affine_inverse();
		for (int j = 0; j < bs; j++) {
			const AABB &baabb = surface.bone_aabbs[j];
			if (baabb.size == Vector3(-1, -1, -1)) {
				continue;
			}
			r_bone_indices.push_back(j);
			r_bone_aabbs.push_back(use_precomputed ? surface.bone_aabbs_skeleton_space[j] : surface.mesh_to_skeleton_xform.xform(baabb));
		}
		if (!r_bone_indices.is_empty()) {
			r_mode = 0;
			return true;
		}
	}
	r_mode = 1;
	r_static_aabb = surface.aabb;
	return true;
}

/**
 * Returns a mesh's GPU AABB profile version.
 * Purpose: Detects surface changes so cached GPU profiles refresh.
 * Parameters: p_mesh - mesh RID.
 * Returns: Version counter or 0 for invalid meshes.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Tracks surface add/remove/clear changes only.
 */
uint64_t MeshStorage::mesh_get_gpu_aabb_version(RID p_mesh) const {
	const Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	return mesh != nullptr ? mesh->gpu_aabb_version : 0;
}

/**
 * Processes the renderer's dirty-skeleton list.
 *
 * Purpose: Uploads CPU-owned skeleton bone data to the skeleton atlas (or
 * per-skeleton buffer), bumps skeleton versions for M4 batched skinning and
 * notifies geometry dependencies. GPU-animated skeletons skip the CPU mirror
 * upload and, when GPU animation is ready, also skip the skeleton-bone
 * dependency notification because their CPU AABB updates are already bypassed
 * by RendererSceneCull and the GPU AABB pass consumes the atlas directly.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears Skeleton::dirty/list flags, increments versions, may
 * upload atlas/per-skeleton buffers and rebuild the atlas uniform set, and may
 * notify dependency trackers for CPU-owned skeletons.
 * Thread safety: Render-thread only.
 * Performance: O(dirty skeletons); atlas path uploads one contiguous range.
 * Limitations: GPU animation must be enabled and ready before dependency
 * notifications are skipped; otherwise the exact CPU notification path runs.
 */
void MeshStorage::_update_dirty_skeletons() {
	GodotProfileZone("MeshStorage::_update_dirty_skeletons");
	RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_SKELETON_UPLOAD);
#ifdef GPU_TRANSACTION_PROFILER_ENABLED
	GpuTxnPassScope gpu_txn_skeleton_upload_scope(GpuTxnPass::UPLOAD);
#endif
	if (!skeleton_dirty_list) {
		return;
	}

	// Read the stage/readiness state once per dirty pass instead of per
	// skeleton. GPU-animated skeletons still bump their version so visible
	// mesh instances refresh their M4 batched-skinning tasks, but their
	// skeleton-bone dependency notification only feeds CPU AABB updates that
	// RendererSceneCull already skips for GPU-owned skeletons.
	const bool gpu_animation_ready = GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) && GDR::is_gpu_animation_ready();

	if (use_skeleton_atlas) {
		// Atlas path: copy all dirty skeleton data into the atlas CPU mirror,
		// then upload the dirty range in ONE bulk call (direct queue write on
		// WebGPU, staging elsewhere). This reduces bridge crossings from N
		// (one per skeleton) to 1.

		uint32_t atlas_dirty_min = UINT32_MAX;
		uint32_t atlas_dirty_max = 0;

		{
			GodotProfileZone("MeshStorage::skeleton_dirty_range");
			RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_SKELETON_MIRROR);
			Skeleton *sk = skeleton_dirty_list;
			while (sk) {
				if (sk->atlas_alloc_size > 0 && !sk->gpu_animated) {
					uint32_t float_offset = sk->atlas_offset * 4; // atlas_offset is in vec4 units
					uint32_t float_count = sk->atlas_alloc_size;

					// Atlas mode writes bone data directly into skeleton_atlas_data;
					// no per-skeleton copy is needed here, only the dirty upload range.
					atlas_dirty_min = MIN(atlas_dirty_min, float_offset);
					atlas_dirty_max = MAX(atlas_dirty_max, float_offset + float_count);
				}

				if (!(sk->gpu_animated && gpu_animation_ready)) {
					sk->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_SKELETON_BONES);
				}
				sk->version++;
				sk->dirty = false;

				Skeleton *next = sk->dirty_list;
				sk->dirty_list = nullptr;
				sk = next;
			}
		}

		skeleton_dirty_list = nullptr;

		// Single GPU upload covering the dirty range.
		if (atlas_dirty_min < atlas_dirty_max) {
			uint32_t byte_offset = atlas_dirty_min * sizeof(float);
			uint32_t byte_size = (atlas_dirty_max - atlas_dirty_min) * sizeof(float);
			{
				GodotProfileZone("MeshStorage::skeleton_gpu_upload");
				RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_SKELETON_GPU_UPLOAD);
				_skeleton_atlas_upload(byte_offset, byte_size, skeleton_atlas_data.ptr() + atlas_dirty_min);
			}
			GPU_TXN_SKELETON_UPLOAD(byte_size, 0);
			{
				GodotProfileZone("MeshStorage::skeleton_uniform_set");
				RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_SKELETON_UNIFORM_SET);
				_skeleton_atlas_rebuild_uniform_set();
			}
		}
	} else {
		// Legacy per-skeleton path.
		while (skeleton_dirty_list) {
			Skeleton *skeleton = skeleton_dirty_list;

			if (skeleton->size && !skeleton->gpu_animated) {
				RD::get_singleton()->buffer_update(skeleton->buffer, 0, skeleton->data.size() * sizeof(float), skeleton->data.ptr());
				GPU_TXN_SKELETON_UPLOAD(skeleton->data.size() * sizeof(float), 1);
			}

			skeleton_dirty_list = skeleton->dirty_list;

			if (!(skeleton->gpu_animated && gpu_animation_ready)) {
				skeleton->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_SKELETON_BONES);
			}
			skeleton->version++;
			skeleton->dirty = false;
			skeleton->dirty_list = nullptr;
		}

		skeleton_dirty_list = nullptr;
	}
}

void MeshStorage::skeleton_update_dependency(RID p_skeleton, DependencyTracker *p_instance) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL(skeleton);

	p_instance->update_dependency(&skeleton->dependency);
}
