/**************************************************************************/
/*  render_forward_clustered.cpp                                          */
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

#include "render_forward_clustered.h"

#include "core/config/project_settings.h"
#include "core/goddem/gdr/gdr.h"
#include "core/object/callable_mp.h"
#include "core/profiling/profiling.h"
#include "main/runtime_profiler.h"
#include "servers/rendering/renderer_rd/environment/fog.h"
#include "servers/rendering/renderer_rd/framebuffer_cache_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/light_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/mesh_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/particles_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server_default.h"
#include "servers/rendering/storage/ltc_lut.gen.h"

#include "modules/modules_enabled.gen.h"

#if defined(_MSC_VER) || defined(__SSE__)
#include <xmmintrin.h>
#define GODDEM_PREFETCH_T0(ptr) _mm_prefetch((const char *)(ptr), _MM_HINT_T0)
#else
#define GODDEM_PREFETCH_T0(ptr) ((void)0)
#endif

#ifdef MODULE_TEXTURE_STREAMING_ENABLED
#include "modules/texture_streaming/texture_streaming.h"
#endif

using namespace RendererSceneRenderImplementation;

#define PRELOAD_PIPELINES_ON_SURFACE_CACHE_CONSTRUCTION 1

#define FADE_ALPHA_PASS_THRESHOLD 0.999

/**
 * Folds every mutable GDR resolved-cache key input into one 64-bit value.
 *
 * Purpose: Lets opaque command-bin construction validate a cached per-surface
 * template with a single 64-bit compare instead of re-reading and comparing
 * every field of the full GdrResolvedCache. The resolved-cache store path and
 * the per-frame bin-build path both call this helper with the same normalized
 * inputs, so equal keys mean identical validation state and unequal keys force
 * the exact per-element fallback.
 * Parameters: p_element_info_value - element flags without the LOD bits;
 * p_owner_flags_base - owner flags without the material-feedback bit;
 * p_xforms_uniform_set - owner transforms uniform set; p_shader - resolved
 * shader; p_mesh_surface - resolved mesh surface; p_material_uniform_set -
 * resolved material uniform set; p_mesh_cache_generation - mesh surface cache
 * generation; p_map_version - shader pipeline map version;
 * p_emulate_point_size - true when point-size emulation is active.
 * Returns: 64-bit validation key; equality implies matching validation state.
 * Side effects: None.
 * Thread safety: Pure function; safe on any thread.
 * Performance: Inline FNV-style mix over nine scalar values.
 * Limitations: Both call sites must fold the exact same inputs in the same
 * order; a key collision is possible in principle (64-bit hash) but the inputs
 * cover every field validated by the per-element fast path.
 */
static _FORCE_INLINE_ uint64_t _gdr_bin_validation_key(uint32_t p_element_info_value, uint32_t p_owner_flags_base, const RID &p_xforms_uniform_set, const SceneShaderForwardClustered::ShaderData *p_shader, const void *p_mesh_surface, const RID &p_material_uniform_set, uint64_t p_mesh_cache_generation, uint32_t p_map_version, bool p_emulate_point_size) {
	uint64_t h = 1469598103934665603ULL;
	h = (h ^ uint64_t(p_element_info_value)) * 1099511628211ULL;
	h = (h ^ uint64_t(p_owner_flags_base)) * 1099511628211ULL;
	h = (h ^ p_xforms_uniform_set.get_id()) * 1099511628211ULL;
	h = (h ^ uint64_t(reinterpret_cast<uintptr_t>(p_shader))) * 1099511628211ULL;
	h = (h ^ uint64_t(reinterpret_cast<uintptr_t>(p_mesh_surface))) * 1099511628211ULL;
	h = (h ^ p_material_uniform_set.get_id()) * 1099511628211ULL;
	h = (h ^ p_mesh_cache_generation) * 1099511628211ULL;
	h = (h ^ uint64_t(p_map_version)) * 1099511628211ULL;
	h = (h ^ (p_emulate_point_size ? 1ULL : 0ULL)) * 1099511628211ULL;
	return h;
}

void RenderForwardClustered::RenderBufferDataForwardClustered::ensure_specular() {
	ERR_FAIL_NULL(render_buffers);

	if (!render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR)) {
		bool msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;
		render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR, get_specular_format(), get_specular_usage_bits(msaa, false, render_buffers->get_can_be_storage()));
		if (msaa) {
			render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR_MSAA, get_specular_format(), get_specular_usage_bits(false, msaa, render_buffers->get_can_be_storage()), render_buffers->get_texture_samples());
		}
	}
}

void RenderForwardClustered::RenderBufferDataForwardClustered::ensure_normal_roughness_texture() {
	ERR_FAIL_NULL(render_buffers);

	if (!render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS)) {
		bool msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;
		render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS, get_normal_roughness_format(), get_normal_roughness_usage_bits(msaa, false, render_buffers->get_can_be_storage()));
		if (msaa) {
			render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS_MSAA, get_normal_roughness_format(), get_normal_roughness_usage_bits(false, msaa, render_buffers->get_can_be_storage()), render_buffers->get_texture_samples());
		}
	}
}

void RenderForwardClustered::RenderBufferDataForwardClustered::ensure_voxelgi() {
	ERR_FAIL_NULL(render_buffers);

	if (!render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI)) {
		bool msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;
		render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI, get_voxelgi_format(), get_voxelgi_usage_bits(msaa, false, render_buffers->get_can_be_storage()));
		if (msaa) {
			render_buffers->create_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI_MSAA, get_voxelgi_format(), get_voxelgi_usage_bits(false, msaa, render_buffers->get_can_be_storage()), render_buffers->get_texture_samples());
		}
	}
}

void RenderForwardClustered::RenderBufferDataForwardClustered::ensure_fsr2(RendererRD::FSR2Effect *p_effect) {
	if (fsr2_context == nullptr) {
		fsr2_context = p_effect->create_context(render_buffers->get_internal_size(), render_buffers->get_target_size());
	}
}

#ifdef METAL_MFXTEMPORAL_ENABLED
bool RenderForwardClustered::RenderBufferDataForwardClustered::ensure_mfx_temporal(RendererRD::MFXTemporalEffect *p_effect) {
	if (mfx_temporal_context == nullptr) {
		RendererRD::MFXTemporalEffect::CreateParams params;
		params.input_size = render_buffers->get_internal_size();
		params.output_size = render_buffers->get_target_size();
		params.input_format = render_buffers->get_base_data_format();
		params.depth_format = render_buffers->get_depth_format(false, false, render_buffers->get_can_be_storage());
		params.motion_format = render_buffers->get_velocity_format();
		params.reactive_format = render_buffers->get_base_data_format(); // Reactive is derived from input.
		params.output_format = render_buffers->get_base_data_format();
		params.motion_vector_scale = render_buffers->get_internal_size();
		mfx_temporal_context = p_effect->create_context(params);
		return true;
	}
	return false;
}
#endif

void RenderForwardClustered::RenderBufferDataForwardClustered::free_data() {
	// JIC, should already have been cleared
	if (render_buffers) {
		render_buffers->clear_context(RB_SCOPE_FORWARD_CLUSTERED);
		render_buffers->clear_context(RB_SCOPE_SSDS);
		render_buffers->clear_context(RB_SCOPE_SSIL);
		render_buffers->clear_context(RB_SCOPE_SSAO);
		render_buffers->clear_context(RB_SCOPE_SSR);
		render_buffers->clear_context(RB_SCOPE_SSCS);
	}

	if (cluster_builder) {
		memdelete(cluster_builder);
		cluster_builder = nullptr;
	}

	if (fsr2_context) {
		memdelete(fsr2_context);
		fsr2_context = nullptr;
	}

#ifdef METAL_MFXTEMPORAL_ENABLED
	if (mfx_temporal_context) {
		memdelete(mfx_temporal_context);
		mfx_temporal_context = nullptr;
	}
#endif

	if (!render_sdfgi_uniform_set.is_null() && RD::get_singleton()->uniform_set_is_valid(render_sdfgi_uniform_set)) {
		RD::get_singleton()->free_rid(render_sdfgi_uniform_set);
	}
}

void RenderForwardClustered::RenderBufferDataForwardClustered::configure(RenderSceneBuffersRD *p_render_buffers) {
	if (render_buffers) {
		// JIC
		free_data();
	}

	render_buffers = p_render_buffers;
	ERR_FAIL_NULL(render_buffers);

	if (cluster_builder == nullptr) {
		cluster_builder = memnew(ClusterBuilderRD);
	}
	cluster_builder->set_shared(RenderForwardClustered::get_singleton()->get_cluster_builder_shared());

	RID sampler = RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	// Note: Color and depth buffer is only used for our debug mode, we don't support stereo rendering for this.
	cluster_builder->setup(p_render_buffers->get_internal_size(), p_render_buffers->get_max_cluster_elements(), p_render_buffers->get_depth_texture(0), sampler, p_render_buffers->get_internal_texture(0));
}

RID RenderForwardClustered::RenderBufferDataForwardClustered::get_color_only_fb() {
	ERR_FAIL_NULL_V(render_buffers, RID());

	bool use_msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;

	RID color = use_msaa ? render_buffers->get_texture(RB_SCOPE_BUFFERS, RB_TEX_COLOR_MSAA) : render_buffers->get_internal_texture();
	RID depth = use_msaa ? render_buffers->get_texture(RB_SCOPE_BUFFERS, RB_TEX_DEPTH_MSAA) : render_buffers->get_depth_texture();

	if (render_buffers->has_texture(RB_SCOPE_VRS, RB_TEXTURE)) {
		RID vrs_texture = render_buffers->get_texture(RB_SCOPE_VRS, RB_TEXTURE);
		return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), color, depth, vrs_texture);
	} else {
		return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), color, depth);
	}
}

RID RenderForwardClustered::RenderBufferDataForwardClustered::get_color_pass_fb(uint32_t p_color_pass_flags) {
	ERR_FAIL_NULL_V(render_buffers, RID());
	bool use_msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;

	int v_count = (p_color_pass_flags & COLOR_PASS_FLAG_MULTIVIEW) ? render_buffers->get_view_count() : 1;
	RID color = use_msaa ? render_buffers->get_texture(RB_SCOPE_BUFFERS, RB_TEX_COLOR_MSAA) : render_buffers->get_internal_texture();

	RID specular;
	if (p_color_pass_flags & COLOR_PASS_FLAG_SEPARATE_SPECULAR) {
		ensure_specular();
		specular = render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, use_msaa ? RB_TEX_SPECULAR_MSAA : RB_TEX_SPECULAR);
	}

	RID velocity_buffer;
	if (p_color_pass_flags & COLOR_PASS_FLAG_MOTION_VECTORS) {
		render_buffers->ensure_velocity();
		velocity_buffer = render_buffers->get_velocity_buffer(use_msaa);
	}

	RID depth = use_msaa ? render_buffers->get_texture(RB_SCOPE_BUFFERS, RB_TEX_DEPTH_MSAA) : render_buffers->get_depth_texture();

	if (render_buffers->has_texture(RB_SCOPE_VRS, RB_TEXTURE)) {
		RID vrs_texture = render_buffers->get_texture(RB_SCOPE_VRS, RB_TEXTURE);
		return FramebufferCacheRD::get_singleton()->get_cache_multiview(v_count, color, specular, velocity_buffer, depth, vrs_texture);
	} else {
		return FramebufferCacheRD::get_singleton()->get_cache_multiview(v_count, color, specular, velocity_buffer, depth);
	}
}

RID RenderForwardClustered::RenderBufferDataForwardClustered::get_depth_fb(DepthFrameBufferType p_type) {
	ERR_FAIL_NULL_V(render_buffers, RID());
	bool use_msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;

	RID depth = use_msaa ? render_buffers->get_texture(RB_SCOPE_BUFFERS, RB_TEX_DEPTH_MSAA) : render_buffers->get_depth_texture();

	switch (p_type) {
		case DEPTH_FB: {
			return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), depth);
		} break;
		case DEPTH_FB_ROUGHNESS: {
			ensure_normal_roughness_texture();

			RID normal_roughness_buffer = render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, use_msaa ? RB_TEX_NORMAL_ROUGHNESS_MSAA : RB_TEX_NORMAL_ROUGHNESS);

			return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), depth, normal_roughness_buffer);
		} break;
		case DEPTH_FB_ROUGHNESS_VOXELGI: {
			ensure_normal_roughness_texture();
			ensure_voxelgi();

			RID normal_roughness_buffer = render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, use_msaa ? RB_TEX_NORMAL_ROUGHNESS_MSAA : RB_TEX_NORMAL_ROUGHNESS);
			RID voxelgi_buffer = render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, use_msaa ? RB_TEX_VOXEL_GI_MSAA : RB_TEX_VOXEL_GI);

			return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), depth, normal_roughness_buffer, voxelgi_buffer);
		} break;
		default: {
			ERR_FAIL_V(RID());
		} break;
	}
}

RID RenderForwardClustered::RenderBufferDataForwardClustered::get_specular_only_fb() {
	bool use_msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;

	RID specular = render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, use_msaa ? RB_TEX_SPECULAR_MSAA : RB_TEX_SPECULAR);

	return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), specular);
}

RID RenderForwardClustered::RenderBufferDataForwardClustered::get_velocity_only_fb() {
	bool use_msaa = render_buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;

	RID velocity = render_buffers->get_texture(RB_SCOPE_BUFFERS, use_msaa ? RB_TEX_VELOCITY_MSAA : RB_TEX_VELOCITY);

	return FramebufferCacheRD::get_singleton()->get_cache_multiview(render_buffers->get_view_count(), velocity);
}

RD::DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::get_specular_format() {
	return RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
}

uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::get_specular_usage_bits(bool p_resolve, bool p_msaa, bool p_storage) {
	return RenderSceneBuffersRD::get_color_usage_bits(p_resolve, p_msaa, p_storage);
}

RD::DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::get_normal_roughness_format() {
	return RD::DATA_FORMAT_R8G8B8A8_UNORM;
}

uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::get_normal_roughness_usage_bits(bool p_resolve, bool p_msaa, bool p_storage) {
	return RenderSceneBuffersRD::get_color_usage_bits(p_resolve, p_msaa, p_storage);
}

RD::DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::get_voxelgi_format() {
	return RD::DATA_FORMAT_R8G8_UINT;
}

uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::get_voxelgi_usage_bits(bool p_resolve, bool p_msaa, bool p_storage) {
	return RenderSceneBuffersRD::get_color_usage_bits(p_resolve, p_msaa, p_storage);
}

void RenderForwardClustered::setup_render_buffer_data(Ref<RenderSceneBuffersRD> p_render_buffers) {
	Ref<RenderBufferDataForwardClustered> data;
	data.instantiate();
	p_render_buffers->set_custom_data(RB_SCOPE_FORWARD_CLUSTERED, data);

	Ref<RendererRD::GI::RenderBuffersGI> rbgi;
	rbgi.instantiate();
	p_render_buffers->set_custom_data(RB_SCOPE_GI, rbgi);
}

bool RenderForwardClustered::free(RID p_rid) {
	if (RendererSceneRenderRD::free(p_rid)) {
		return true;
	}
	return false;
}

void RenderForwardClustered::update() {
	RendererSceneRenderRD::update();
	_update_global_pipeline_data_requirements_from_project();
	_update_global_pipeline_data_requirements_from_light_storage();
}

/// RENDERING ///

namespace {

/**
 * One entry of the thread-local shared GDR pipeline cache.
 *
 * Purpose: Lets thousands of instances of the same surface/shader resolve a
 * pipeline once instead of missing the per-surface two-entry cache on their
 * first draw.
 * Parameters: N/A (plain cache record).
 * Returns: N/A.
 * Side effects: None by itself; written and read by
 * _gdr_resolve_pipeline_indirect().
 * Thread safety: Each render thread owns its own cache array
 * (thread_local), so no locking is required.
 * Performance: Direct-mapped lookup keyed by pipeline hash and shader
 * pointer; O(1) with a single array slot probe.
 * Limitations: Collisions evict the previous entry; correctness relies on
 * the full key (hash, shader, map_version) being compared on lookup.
 */
struct GdrSharedPipelineCacheEntry {
	SceneShaderForwardClustered::ShaderData *shader = nullptr; ///< Shader that owns the pipeline.
	uint32_t hash = 0; ///< PipelineKey hash.
	uint32_t map_version = 0; ///< Shader pipeline map version at insertion.
	RID pipeline_rd; ///< Resolved render pipeline RID.
};

/** Direct-mapped per-thread shared pipeline cache (256 slots). */
thread_local GdrSharedPipelineCacheEntry gdr_shared_pipeline_cache[256];

} // namespace

/**
 * See render_forward_clustered.h: selects direct vs GDR indirect rendering
 * once at the render-list boundary.
 *
 * Purpose: Combines the stage switch, Auto-mode workload threshold and
 * element range into a single decision so inner loops do not re-evaluate
 * global configuration.
 * Parameters: p_from_element - first element index to render.
 * p_to_element - one-past-last element index to render.
 * Returns: true when the GDR indirect implementation should run.
 * Side effects: None.
 * Thread safety: Render-thread only; reads GDR atomics.
 * Performance: O(1); called once per render-list call.
 * Limitations: Empty ranges and Auto mode below 1,024 elements use the
 * direct path.
 */
bool RenderForwardClustered::_gdr_use_indirect_draw(uint32_t p_from_element, uint32_t p_to_element) const {
	if (!GDR::is_stage_enabled(GDR::STAGE_GPU_INDIRECT_DRAW)) {
		return false;
	}
	const uint32_t element_count = p_to_element > p_from_element ? p_to_element - p_from_element : 0;
	if (element_count == 0) {
		return false;
	}
	return !(GDR::get_mode() == GDR::MODE_AUTO && element_count < 1024);
}

/**
 * See render_forward_clustered.h: reports whether opaque command bins can run.
 *
 * Purpose: Gates the compact opaque bin path on the command-bin stage switch
 * and its prerequisite stages (indirect draw and instance-prep descriptor
 * building). Double builds keep the exact per-element fallback.
 * Parameters: None.
 * Returns: true when the stage switch and prerequisites are active.
 * Side effects: None.
 * Thread safety: Render-thread only; reads GDR atomics.
 * Performance: O(1); one atomic bitmask load and a few bit tests.
 * Limitations: Returns false in double-precision builds.
 */
bool RenderForwardClustered::_gdr_command_bins_ready() const {
#ifndef REAL_T_IS_DOUBLE
	return GDR::is_stage_enabled(GDR::STAGE_GPU_COMMAND_BINS) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INDIRECT_DRAW) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INSTANCE_PREP);
#else
	return false;
#endif
}

/**
 * See render_forward_clustered.h: reports whether GPU spatial bounds can run.
 *
 * Purpose: Single capability/switch gate for the GPU world-AABB computation
 * and its use by the GPU culling shader. Requires the spatial stage switch
 * plus the culling stage prerequisites (indirect draw and instance prep), and
 * is supported only in float builds.
 * Parameters: None.
 * Returns: true when the stage switch and prerequisites are active.
 * Side effects: None.
 * Thread safety: Render-thread only; reads GDR atomics.
 * Performance: O(1); called at fill/render-list boundaries.
 * Limitations: Double-precision builds always return false.
 */
bool RenderForwardClustered::_gdr_spatial_stage_ready() const {
#ifndef REAL_T_IS_DOUBLE
	return GDR::is_stage_enabled(GDR::STAGE_GPU_SPATIAL_PROCESSING) && _gdr_culling_stage_ready();
#else
	return false;
#endif
}

/**
 * See render_forward_clustered.h: queues one instance's local AABB change.
 *
 * Purpose: Stages skinned-mesh AABB changes directly as a compact
 * GdrDirtyBounds entry for the GPU spatial bounds buffer instead of a full
 * instance upload or a later scattered instance lookup.
 * Parameters: p_instance - instance whose local AABB changed.
 * Returns: Nothing.
 * Side effects: Appends a GdrDirtyBounds entry to gdr_dirty_bounds_upload.
 * Thread safety: Render-thread only.
 * Performance: O(1) record write from the hot instance already in cache.
 * Limitations: Caller clears gdr_bounds_dirty before queueing to avoid
 * duplicate entries for the same frame.
 */
void RenderForwardClustered::_gdr_queue_bounds_dirty(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr || p_instance->gdr_instance_id == UINT32_MAX) {
		return;
	}
	GdrDirtyBounds entry;
	entry.id = p_instance->gdr_instance_id;
	const AABB &aabb = p_instance->aabb;
	entry.aabb_min[0] = aabb.position.x;
	entry.aabb_min[1] = aabb.position.y;
	entry.aabb_min[2] = aabb.position.z;
	entry.aabb_max[0] = aabb.position.x + aabb.size.x;
	entry.aabb_max[1] = aabb.position.y + aabb.size.y;
	entry.aabb_max[2] = aabb.position.z + aabb.size.z;
	entry.pad = 0u;
	gdr_dirty_bounds_upload.push_back(entry);
}

/**
 * See render_forward_clustered.h: queues all live instances' local AABBs.
 *
 * Purpose: Seeds the GPU local-AABB mirror when spatial bounds tracking
 * becomes active so the spatial compute pass has valid input bounds.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Appends every live instance id to gdr_dirty_bounds_ids.
 * Thread safety: Render-thread only.
 * Performance: Linear in live instance count; rare transition only.
 * Limitations: Requires the owner table to be current.
 */
void RenderForwardClustered::_gdr_queue_all_bounds_dirty() {
	for (uint32_t id = 0; id < gdr_instance_alive.size(); id++) {
		if (gdr_instance_alive[id] && gdr_instance_owners[id] != nullptr) {
			gdr_dirty_bounds_ids.push_back(id);
		}
	}
}

/**
 * See render_forward_clustered.h: invalidates the opaque command bins.
 *
 * Purpose: Prevents stale bin entries from being reused when the opaque list
 * is rebuilt by a path that does not populate the bins (CPU instance fill or
 * disabled command-bin stage).
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears gdr_bin_available for both pass slots.
 * Thread safety: Render-thread only.
 * Performance: Two boolean stores.
 * Limitations: None.
 */
void RenderForwardClustered::_gdr_reset_opaque_bins() {
	gdr_bin_available[0] = false;
	gdr_bin_available[1] = false;
}

/**
 * See render_forward_clustered.h: resizes and arms the opaque command bins.
 *
 * Purpose: Allocates per-element bin storage for the current opaque fill and
 * initializes validity flags before the descriptor loop captures entries.
 * Debug draw modes bypass the bins so the per-element resolver keeps their
 * exact behaviour.
 * Parameters: p_element_total - number of elements in the opaque list.
 * Returns: Nothing.
 * Side effects: Resizes gdr_bin_entries for both passes and sets availability
 * (or disables them in debug draw modes).
 * Thread safety: Render-thread only.
 * Performance: Two vector resizes per frame; entries are overwritten in the
 * descriptor loop.
 * Limitations: Only call for the opaque render list at offset 0.
 */
void RenderForwardClustered::_gdr_prepare_opaque_bins(uint32_t p_element_total) {
	gdr_bin_entries[0].resize(p_element_total);
	gdr_bin_entries[1].resize(p_element_total);
	gdr_bin_available[0] = true;
	gdr_bin_available[1] = true;
#ifdef DEBUG_ENABLED
	if (unlikely(get_debug_draw_mode() != RSE::VIEWPORT_DEBUG_DRAW_DISABLED)) {
		// Debug draw modes need the per-element resolver's exact behaviour.
		gdr_bin_available[0] = false;
		gdr_bin_available[1] = false;
	}
#endif
}

/**
 * See render_forward_clustered.h: fills one opaque bin entry from its template.
 *
 * Purpose: Replaces the per-element resolved-cache validation with a single
 * validation-key compare against the surface's compact per-pass template, then
 * copies the template's static draw fields and resolves only the LOD-dependent
 * index array/count. Any mismatch falls back to the exact generic resolver.
 * Parameters: p_surface - opaque surface cache; p_element_info - element
 * flags/LOD; p_pass_index - 0 color, 1 depth; r_entry - entry to fill.
 * Returns: Nothing.
 * Side effects: Writes r_entry (VALID, SKIP or FALLBACK).
 * Thread safety: Render-thread only.
 * Performance: One 64-byte template read and one key compare; only LOD index
 * state is resolved per frame.
 * Limitations: Mirrors _gdr_try_fast_cached_element() eligibility and
 * validation; ineligible or stale elements are marked GDR_BIN_FALLBACK.
 */
void RenderForwardClustered::_gdr_fill_opaque_bin_pass(const GeometryInstanceSurfaceDataCache *p_surface, const RenderElementInfo &p_element_info, int p_pass_index, GdrBinEntry &r_entry) {
	const GeometryInstanceSurfaceDataCache::GdrOpaqueBinTemplate &tpl = p_surface->gdr_bin_template[p_pass_index];
	if (!(tpl.flags & GeometryInstanceSurfaceDataCache::GDR_BIN_TEMPLATE_VALID) || !p_surface->gdr_desc_instance_single) {
		r_entry.flags = GDR_BIN_FALLBACK;
		return;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	const bool use_shadow_material = p_pass_index == 1;
	const SceneShaderForwardClustered::ShaderData *shader = use_shadow_material ? p_surface->shader_shadow : p_surface->shader;
	void *mesh_surface = use_shadow_material ? p_surface->surface_shadow : p_surface->surface;
	const RID &material_uniform_set = use_shadow_material ? p_surface->material_uniform_set_shadow : p_surface->material_uniform_set;

	// 1. Validate the cached template against the current per-frame state.
	const uint64_t key = _gdr_bin_validation_key(
			p_element_info.value & ~0xFFu,
			p_surface->gdr_desc_owner_flags,
			p_surface->gdr_desc_xforms_uniform_set,
			shader,
			mesh_surface,
			material_uniform_set,
			mesh_storage->mesh_surface_get_cache_generation(mesh_surface),
			shader->pipeline_hash_map.get_map_version(),
			shader->uses_point_size && scene_shader.emulate_point_size);
	if (key != tpl.validation_key) {
		r_entry.flags = GDR_BIN_FALLBACK;
		return;
	}

	// 2. Resolve only the LOD-dependent index state and copy the static template.
	const RID index_array_rd = mesh_storage->mesh_surface_get_index_array(mesh_surface, p_element_info.lod_index);
	if (!index_array_rd.is_valid()) {
		r_entry.flags = GDR_BIN_FALLBACK;
		return;
	}
	r_entry.pipeline_rd = tpl.pipeline_rd;
	r_entry.vertex_array_rd = tpl.vertex_array_rd;
	r_entry.index_array_rd = index_array_rd;
	r_entry.material_uniform_set = tpl.material_uniform_set;
	r_entry.xforms_uniform_set = p_surface->gdr_desc_xforms_uniform_set;
	r_entry.material = p_surface->material;
	r_entry.pass_id = tpl.pass_id;
	r_entry.base_vertex = tpl.base_vertex;
	r_entry.index_count = mesh_storage->mesh_surface_get_lod_index_count(mesh_surface, p_element_info.lod_index);
	r_entry.push_constant_size = tpl.push_constant_size;
	r_entry.uv_offset = tpl.uv_offset;
	r_entry.owner_flags = tpl.owner_flags;
	r_entry.color_pass_inclusion_mask = p_surface->color_pass_inclusion_mask;
	r_entry.flags = GDR_BIN_VALID |
			((tpl.flags & GeometryInstanceSurfaceDataCache::GDR_BIN_TEMPLATE_USES_TIME) ? GDR_BIN_USES_TIME : 0u) |
			(p_surface->gdr_desc_material_feedback_valid ? GDR_BIN_FEEDBACK_VALID : 0u);
}

/**
 * See render_forward_clustered.h: fills both pass slots for an opaque element.
 *
 * Purpose: Marks empty-instance elements as skipped and fills color/depth bin
 * entries independently; ineligible or stale entries are marked for the exact
 * generic per-element fallback.
 * Parameters: p_surface - opaque surface cache; p_element_info - element
 * flags/LOD; p_index - element index in the bin arrays.
 * Returns: Nothing.
 * Side effects: Writes both bin entries.
 * Thread safety: Render-thread only.
 * Performance: Two template validations per element on the descriptor path.
 * Limitations: Requires _gdr_prepare_opaque_bins() to have sized the vectors.
 */
void RenderForwardClustered::_gdr_fill_opaque_bin_entries(const GeometryInstanceSurfaceDataCache *p_surface, const RenderElementInfo &p_element_info, uint32_t p_index) {
	GdrBinEntry &color_entry = gdr_bin_entries[0][p_index];
	GdrBinEntry &depth_entry = gdr_bin_entries[1][p_index];
	if (p_surface->gdr_desc_instance_empty) {
		color_entry.flags = GDR_BIN_SKIP;
		depth_entry.flags = GDR_BIN_SKIP;
		return;
	}
	_gdr_fill_opaque_bin_pass(p_surface, p_element_info, 0, color_entry);
	_gdr_fill_opaque_bin_pass(p_surface, p_element_info, 1, depth_entry);
}

/**
 * See render_forward_clustered.h: reports whether GPU culling prerequisites
 * are active for the scene-cull bypass.
 *
 * Purpose: Lets RendererSceneCull skip only the main-view geometry frustum
 * test when the Forward+ renderer can actually cull elements on the GPU. The
 * handoff stays open while the opaque layout is stable or while the GPU-LOD
 * path is active (its masked signature is meant to absorb animated churn, and
 * closing the handoff on a transient change would itself alter the element set).
 * Parameters: None.
 * Returns: true when the culling, indirect-draw and instance-prep stages are
 * enabled in a float build and either layout or GPU-LOD handoff is active.
 * Side effects: None.
 * Thread safety: Render-thread / worker-thread read of GDR atomics and the
 * previous frame's stability flag.
 * Performance: O(1).
 * Limitations: Does not apply the Auto-mode workload threshold; callers
 * apply that using their scene size.
 */
bool RenderForwardClustered::_gdr_culling_stage_ready() const {
#ifndef REAL_T_IS_DOUBLE
	return GDR::is_stage_enabled(GDR::STAGE_GPU_CULLING) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INDIRECT_DRAW) &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_INSTANCE_PREP);
#else
	return false;
#endif
}

bool RenderForwardClustered::is_gdr_gpu_culling_active() const {
	// Once a GPU-LOD list is active, its masked layout signature is designed to
	// absorb animated LOD/depth churn. Keep the CPU frustum-culling handoff open
	// through transient layout instability: letting a single element-count change
	// re-enable CPU frustum culling changes the opaque element set itself, which
	// drops layout stability again and creates a self-sustaining fallback loop
	// that also forces GPU animation onto the exact full-rate CPU path.
	const bool gpu_lod_layout = _gdr_gpu_lod_ready() && gdr_render_list_gpu_lod_active[RENDER_LIST_OPAQUE];
	return _gdr_culling_stage_ready() && (gdr_gpu_culling_scene_active || gpu_lod_layout);
}

/**
 * Returns the mirrored GPU-animated world AABB for a geometry instance.
 *
 * Purpose: Supplies RendererSceneCull with exact GPU skinned bounds for shadow
 * caster culling while GPU animation owns the skeleton (the CPU instance AABB is
 * stale then). Only set for Forward+ GDR geometry instances whose AABB pass
 * produced bounds on a recent frame.
 * Parameters: p_instance - geometry instance; r_min/r_max - outputs (world AABB).
 * Returns: true when valid mirrored bounds were written.
 * Side effects: Writes r_min/r_max.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Bounds lag one frame; only GPU-animated skinned instances.
 */
bool RenderForwardClustered::gdr_get_animated_instance_bounds(const RenderGeometryInstance *p_instance, float r_min[3], float r_max[3]) const {
	const GeometryInstanceForwardClustered *inst = static_cast<const GeometryInstanceForwardClustered *>(p_instance);
	if (inst == nullptr || !inst->gdr_shadow_world_valid) {
		return false;
	}
	r_min[0] = inst->gdr_shadow_world_min[0];
	r_min[1] = inst->gdr_shadow_world_min[1];
	r_min[2] = inst->gdr_shadow_world_min[2];
	r_max[0] = inst->gdr_shadow_world_max[0];
	r_max[1] = inst->gdr_shadow_world_max[1];
	r_max[2] = inst->gdr_shadow_world_max[2];
	return true;
}

/**
 * See render_forward_clustered.h: decides whether GPU culling runs for a call.
 *
 * Purpose: Evaluates the stage switches, prerequisite stages, float-build
 * support and Auto-mode threshold once at the render-list boundary.
 * Parameters: p_element_count - number of elements in the render-list call.
 * Returns: true when the persistent GPU-culled command stream may run.
 * Side effects: None.
 * Thread safety: Render-thread only; reads GDR atomics.
 * Performance: O(1); one call per render list.
 * Limitations: Double builds and small Auto-mode calls fall back to CPU.
 */
bool RenderForwardClustered::_gdr_use_gpu_culling(uint32_t p_element_count) const {
#ifndef REAL_T_IS_DOUBLE
	if (!_gdr_culling_stage_ready() || p_element_count == 0) {
		return false;
	}
	return !(GDR::get_mode() == GDR::MODE_AUTO && p_element_count < 4096);
#else
	return false;
#endif
}

/**
 * See render_forward_clustered.h: gates GPU LOD selection for the current view.
 *
 * Purpose: Combines the gpu_lod stage switch, float-build support, GPU
 * spatial/culling prerequisites and the perspective-camera requirement so the
 * render-list layout can ignore LOD/depth-layer ordering when the shader
 * reproduces mesh_surface_get_lod() exactly.
 * Parameters: None (reads GDR atomics and gdr_scene_camera_orthogonal).
 * Returns: true when GPU LOD selection may replace CPU index-range selection.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1) after stage checks.
 * Limitations: Orthogonal cameras and disabled prerequisite stages fall back
 * to the exact CPU LOD path.
 */
bool RenderForwardClustered::_gdr_gpu_lod_ready() const {
#ifndef REAL_T_IS_DOUBLE
	return GDR::is_stage_enabled(GDR::STAGE_GPU_LOD) && _gdr_spatial_stage_ready() && !gdr_scene_camera_orthogonal;
#else
	return false;
#endif
}

/**
 * See render_forward_clustered.h: conservative per-element GPU LOD eligibility.
 *
 * Purpose: Ensures elements whose mesh surface has generated LODs will draw
 * through an indirect command whose index array/count can be rewritten by the
 * culling shader; any fallback element could otherwise freeze a stale LOD in
 * the cached stream, so its presence disables GPU LOD for the whole list.
 * Parameters: p_surface - surface cache element to test.
 * Returns: true when the element is safe for GPU LOD (always true for
 * surfaces without generated LODs, whose index range never changes).
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Cached field checks plus one MeshStorage query for LOD surfaces.
 * Limitations: Conservatively disables GPU LOD for multimesh, particles,
 * multi-instance and emulated-point-size elements.
 */
bool RenderForwardClustered::_gdr_gpu_lod_element_safe(GeometryInstanceSurfaceDataCache *p_surface) {
	if (p_surface == nullptr || p_surface->owner == nullptr) {
		return false;
	}
	// Cache the eligibility decision per surface cache; the policy inputs only
	// change on mesh/material/owner changes, so the hot descriptor-build loop
	// avoids repeated MeshStorage queries on animated scenes.
	const uint64_t key =
			(uint64_t(reinterpret_cast<uintptr_t>(p_surface->surface)) * 0x9E3779B97F4A7C15ULL) ^
			(uint64_t(reinterpret_cast<uintptr_t>(p_surface->shader)) << 1) ^
			(uint64_t(reinterpret_cast<uintptr_t>(p_surface->shader_shadow)) << 2) ^
			(uint64_t(p_surface->owner->base_flags) << 3) ^
			(uint64_t(p_surface->gdr_desc_instance_single ? 1u : 0u) << 4) ^
			(uint64_t(scene_shader.emulate_point_size ? 1u : 0u) << 5);
	if (p_surface->gdr_gpu_lod_safe_valid && p_surface->gdr_gpu_lod_safe_key == key) {
		return p_surface->gdr_gpu_lod_safe_value;
	}
	bool safe = true;
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage->mesh_surface_has_lod(p_surface->surface)) {
		const uint32_t owner_flags = p_surface->owner->base_flags;
		const bool owner_multimesh = (owner_flags & INSTANCE_DATA_FLAG_MULTIMESH) != 0;
		const bool owner_particles = (owner_flags & INSTANCE_DATA_FLAG_PARTICLES) != 0;
		const bool owner_multimesh_indirect = (owner_flags & INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT) != 0;
		// A regular MultiMesh never repeats into merged elements (it draws all
		// of its instances from one element), so one GPU-selected LOD is valid
		// for the whole MultiMesh just like the CPU LOD selector. Keep rejecting
		// repeated multi-instance elements, particles and indirect multimeshes.
		const bool safe_multimesh = owner_multimesh && !owner_particles && !owner_multimesh_indirect;
		if (!mesh_storage->mesh_surface_has_gpu_lod(p_surface->surface)) {
			safe = false;
		} else if (!p_surface->gdr_desc_instance_single && !safe_multimesh) {
			safe = false;
		} else if (owner_particles || owner_multimesh_indirect) {
			safe = false;
		} else if (scene_shader.emulate_point_size) {
			if (p_surface->shader != nullptr && p_surface->shader->uses_point_size) {
				safe = false;
			}
			if (p_surface->shader_shadow != nullptr && p_surface->shader_shadow->uses_point_size) {
				safe = false;
			}
		}
	}
	p_surface->gdr_gpu_lod_safe_key = key;
	p_surface->gdr_gpu_lod_safe_value = safe;
	p_surface->gdr_gpu_lod_safe_valid = true;
	return safe;
}

/**
 * See render_forward_clustered.h: maps parameters to a render-list slot.
 *
 * Purpose: Finds the persistent cache and descriptor-buffer slot for the
 * render list whose element pointer is stored in RenderListParameters.
 * Parameters: p_params - current render-list parameters.
 * Returns: RenderListType index, or -1 when the pointer is not a known list.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Four pointer comparisons.
 * Limitations: Only matches this renderer's render_list[] storage.
 */
int RenderForwardClustered::_gdr_find_render_list_type(const RenderListParameters *p_params) const {
	if (p_params == nullptr || p_params->elements == nullptr) {
		return -1;
	}
	for (int i = 0; i < RENDER_LIST_MAX; i++) {
		if (render_list[i].elements.ptr() == p_params->elements) {
			return i;
		}
	}
	return -1;
}

/**
 * See render_forward_clustered.h: fills culling frustum planes.
 *
 * Purpose: Extracts the six main-view frustum planes once per pass for the
 * GPU culling compute shader.
 * Parameters: p_params - parameters to fill; p_projection - camera projection;
 * p_transform - camera world transform.
 * Returns: Nothing.
 * Side effects: Writes gdr_frustum_planes and gdr_frustum_valid.
 * Thread safety: Render-thread only.
 * Performance: One projection-plane extraction per main pass.
 * Limitations: Leaves the frustum invalid when the projection is not a
 * six-plane frustum (falls back to CPU-culled commands).
 */
void RenderForwardClustered::_gdr_fill_render_list_frustum(RenderListParameters *p_params, const Projection &p_projection, const Transform3D &p_transform) const {
	Vector<Plane> planes = p_projection.get_projection_planes(p_transform);
	if (planes.size() != 6) {
		p_params->gdr_frustum_valid = false;
		return;
	}
	for (uint32_t i = 0; i < 6; i++) {
		const Plane &plane = planes[i];
		p_params->gdr_frustum_planes[i * 4 + 0] = plane.normal.x;
		p_params->gdr_frustum_planes[i * 4 + 1] = plane.normal.y;
		p_params->gdr_frustum_planes[i * 4 + 2] = plane.normal.z;
		p_params->gdr_frustum_planes[i * 4 + 3] = plane.d;
	}
	p_params->gdr_frustum_valid = true;
}

/**
 * See render_forward_clustered.h: finds or allocates a command cache entry.
 *
 * Purpose: Reuses a persistent draw-item/command/template stream when the
 * render-list layout, pass identity and structural state are unchanged.
 * Parameters: p_render_list - render-list slot; p_params - current parameters;
 * p_pass_id - current pass identity; p_from_element / p_to_element - call
 * range; p_signature - layout signature; p_state_generation - global state
 * generation.
 * Returns: Cache entry pointer; entry->valid is true on a hit, false when the
 * caller must rebuild it.
 * Side effects: May append to the per-list cache vector or reset a stale slot.
 * Thread safety: Render-thread only.
 * Performance: Linear scan of at most four entries.
 * Limitations: Only used for opaque/motion/alpha render lists.
 */
RenderForwardClustered::GdrRenderListCacheEntry *RenderForwardClustered::_gdr_get_render_list_cache(int p_render_list, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element, uint64_t p_signature, uint64_t p_state_generation) {
	LocalVector<GdrRenderListCacheEntry> &entries = gdr_render_list_cache[p_render_list];
	for (uint32_t i = 0; i < entries.size(); i++) {
		GdrRenderListCacheEntry &entry = entries[i];
		if (entry.valid &&
				entry.signature == p_signature &&
				entry.pass_id == p_pass_id &&
				entry.state_generation == p_state_generation &&
				entry.element_offset == p_params->element_offset &&
				entry.from_element == p_from_element &&
				entry.to_element == p_to_element &&
				entry.element_count == uint32_t(p_params->element_count)) {
			return &entry;
		}
	}

	GdrRenderListCacheEntry *slot = nullptr;
	for (uint32_t i = 0; i < entries.size(); i++) {
		if (!entries[i].valid) {
			slot = &entries[i];
			break;
		}
	}
	if (slot == nullptr) {
		if (entries.size() < 8) {
			entries.push_back(GdrRenderListCacheEntry());
			slot = &entries[entries.size() - 1];
		} else {
			const uint32_t next = gdr_render_list_cache_next[p_render_list] % entries.size();
			gdr_render_list_cache_next[p_render_list] = (next + 1u) % entries.size();
			slot = &entries[next];
		}
	}
	slot->valid = false;
	slot->draw_items.clear();
	slot->indirect_commands.clear();
	slot->templates.clear();
	slot->has_indirect = false;
	slot->requests_redraw = false;
	slot->templates_uploaded = false;
	slot->signature = p_signature;
	slot->pass_id = p_pass_id;
	slot->state_generation = p_state_generation;
	slot->element_offset = p_params->element_offset;
	slot->from_element = p_from_element;
	slot->to_element = p_to_element;
	slot->element_count = uint32_t(p_params->element_count);
	return slot;
}

/**
 * See render_forward_clustered.h: frees a cached culling uniform set safely.
 *
 * Purpose: Releases a uniform set only when the RenderingDevice still owns
 * it (dependent sets may already have been auto-freed).
 * Parameters: r_uniform_set - RID to free and clear.
 * Returns: Nothing.
 * Side effects: Calls RenderingDevice::free_rid when valid and clears the RID.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Only for sets created by _gdr_get_cull_uniform_set().
 */
void RenderForwardClustered::_gdr_free_cull_uniform_set(RID &r_uniform_set) {
	if (r_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(r_uniform_set)) {
		RD::get_singleton()->free_rid(r_uniform_set);
	}
	r_uniform_set = RID();
}

/**
 * See render_forward_clustered.h: ensures a GPU template buffer exists.
 *
 * Purpose: Allocates or grows the persistent template buffer for a cached
 * command stream and invalidates uniform sets that referenced the old one.
 * Parameters: r_entry - cache entry; p_count - required template count.
 * Returns: true when the template buffer is valid and large enough.
 * Side effects: May free/recreate the buffer and invalidate cached uniform
 * sets; resets templates_uploaded and bumps template_generation.
 * Thread safety: Render-thread only.
 * Performance: Early-out when capacity suffices.
 * Limitations: p_count must be > 0.
 */
bool RenderForwardClustered::_gdr_ensure_cull_template_buffer(GdrRenderListCacheEntry &r_entry, uint32_t p_count) {
	if (p_count == 0u) {
		return false;
	}
	if (r_entry.template_buffer.is_valid() && r_entry.template_capacity >= p_count) {
		return true;
	}
	uint32_t capacity = r_entry.template_capacity == 0u ? 64u : r_entry.template_capacity;
	while (capacity < p_count) {
		capacity *= 2u;
	}
	if (r_entry.template_buffer.is_valid()) {
		const RID old_buffer = r_entry.template_buffer;
		for (GdrCullUniformEntry &entry : gdr_cull_uniform_sets) {
			if (entry.template_buffer == old_buffer) {
				_gdr_free_cull_uniform_set(entry.uniform_set);
				entry.template_buffer = RID();
			}
		}
		RD::get_singleton()->free_rid(old_buffer);
	}
	r_entry.template_buffer = RD::get_singleton()->storage_buffer_create(capacity * sizeof(GdrCullCommandTemplate));
	r_entry.template_capacity = capacity;
	r_entry.template_generation++;
	r_entry.templates_uploaded = false;
	return r_entry.template_buffer.is_valid();
}

/**
 * See render_forward_clustered.h: uploads cached command templates.
 *
 * Purpose: Pushes CPU-built culling templates into the persistent template
 * buffer after a cache rebuild.
 * Parameters: r_entry - cache entry whose templates are populated.
 * Returns: Nothing.
 * Side effects: Calls buffer_update and marks templates uploaded.
 * Thread safety: Render-thread only.
 * Performance: One upload per cache rebuild.
 * Limitations: Requires a valid template buffer.
 */
void RenderForwardClustered::_gdr_upload_cull_templates(GdrRenderListCacheEntry &r_entry) {
	if (!r_entry.template_buffer.is_valid() || r_entry.templates.is_empty()) {
		return;
	}
	const uint32_t bytes = r_entry.templates.size() * sizeof(GdrCullCommandTemplate);
	RD::get_singleton()->buffer_update(r_entry.template_buffer, 0, bytes, r_entry.templates.ptr(), true);
	r_entry.templates_uploaded = true;
}

/**
 * See render_forward_clustered.h: returns a cached culling uniform set.
 *
 * Purpose: Binds metadata, element descriptors, templates and the output
 * command buffer for the culling compute shader, reusing sets across frames.
 * Parameters: p_render_list - render-list slot; p_template_buffer - template
 * buffer RID; p_template_generation - template generation; p_output_buffer -
 * output indirect command buffer RID.
 * Returns: Valid uniform set RID, or an invalid RID on failure.
 * Side effects: May create a uniform set and prune stale cache entries.
 * Thread safety: Render-thread only.
 * Performance: Linear scan of a small cache; O(1) on hit.
 * Limitations: Requires prep buffers and the render list's descriptor buffer.
 */
RID RenderForwardClustered::_gdr_get_cull_uniform_set(int p_render_list, const RID &p_template_buffer, uint64_t p_template_generation, const RID &p_output_buffer) {
	for (GdrCullUniformEntry &entry : gdr_cull_uniform_sets) {
		if (entry.uniform_set.is_valid() &&
				entry.render_list == uint32_t(p_render_list) &&
				entry.output_buffer == p_output_buffer &&
				entry.template_buffer == p_template_buffer &&
				entry.template_generation == p_template_generation &&
				entry.prep_generation == gdr_prep_buffer_generation &&
				RD::get_singleton()->uniform_set_is_valid(entry.uniform_set)) {
			return entry.uniform_set;
		}
	}
	if (!gdr_instance_meta_buffer.is_valid() || !gdr_surface_meta_buffer.is_valid() || !gdr_lod_profile_buffer.is_valid() || !gdr_element_desc_buffers[p_render_list].is_valid() || !p_template_buffer.is_valid() || !p_output_buffer.is_valid()) {
		return RID();
	}

	// Prune stale entries before creating a new set so the cache stays bounded.
	if (gdr_cull_uniform_sets.size() >= 64u) {
		for (uint32_t i = 0; i < gdr_cull_uniform_sets.size();) {
			GdrCullUniformEntry &entry = gdr_cull_uniform_sets[i];
			if (!entry.uniform_set.is_valid() || !RD::get_singleton()->uniform_set_is_valid(entry.uniform_set) ||
					entry.template_generation != p_template_generation || entry.prep_generation != gdr_prep_buffer_generation) {
				_gdr_free_cull_uniform_set(entry.uniform_set);
				gdr_cull_uniform_sets.remove_at(i);
				continue;
			}
			i++;
		}
	}

	Vector<RD::Uniform> uniforms;
	auto add_uniform = [&](uint32_t p_binding, RID p_rid) {
		RD::Uniform u;
		u.binding = p_binding;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_rid);
		uniforms.push_back(u);
	};
	add_uniform(0, gdr_instance_meta_buffer);
	add_uniform(1, gdr_element_desc_buffers[p_render_list]);
	add_uniform(2, p_template_buffer);
	add_uniform(3, p_output_buffer);
	add_uniform(4, gdr_lod_profile_buffer);
	const RID shader = gdr_cull_shader.version_get_shader(gdr_cull_shader_version, 0);
	if (!shader.is_valid()) {
		return RID();
	}
	RID uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);
	if (!uniform_set.is_valid()) {
		return RID();
	}
	GdrCullUniformEntry new_entry;
	new_entry.uniform_set = uniform_set;
	new_entry.output_buffer = p_output_buffer;
	new_entry.template_buffer = p_template_buffer;
	new_entry.template_generation = p_template_generation;
	new_entry.prep_generation = gdr_prep_buffer_generation;
	new_entry.render_list = uint32_t(p_render_list);
	gdr_cull_uniform_sets.push_back(new_entry);
	return uniform_set;
}

/**
 * See render_forward_clustered.h: dispatches the GPU culling/LOD compute pass.
 *
 * Purpose: Reads persistent instance metadata, element descriptors, command
 * templates and GPU LOD profiles, then writes the output indirect command
 * buffer with culled instance counts and per-element index range/LOD choices.
 * Parameters: p_render_list - render-list slot; r_entry - cache entry;
 * p_params - render-list parameters with frustum planes, camera origin and
 * LOD thresholds; p_output_buffer - destination indirect command buffer.
 * Returns: true when the compute pass was recorded; false on fallback.
 * Side effects: Records one compute dispatch.
 * Thread safety: Render-thread only.
 * Performance: O(1) CPU work; one dispatch per cached render-list pass.
 * Limitations: Requires valid frustum planes, templates and uniform set.
 */
bool RenderForwardClustered::_gdr_dispatch_cull(int p_render_list, GdrRenderListCacheEntry &r_entry, const RenderListParameters *p_params, const RID &p_output_buffer) {
	if (!p_params->gdr_frustum_valid || r_entry.templates.is_empty() || !gdr_cull_pipeline.is_valid()) {
		return false;
	}
	const RID uniform_set = _gdr_get_cull_uniform_set(p_render_list, r_entry.template_buffer, r_entry.template_generation, p_output_buffer);
	if (!uniform_set.is_valid()) {
		return false;
	}
	GdrCullParams params;
	for (int i = 0; i < 24; i++) {
		params.planes[i] = p_params->gdr_frustum_planes[i];
	}
	params.camera_pos[0] = p_params->gdr_lod_camera_pos.x;
	params.camera_pos[1] = p_params->gdr_lod_camera_pos.y;
	params.camera_pos[2] = p_params->gdr_lod_camera_pos.z;
	params.camera_pos[3] = 0.0f;
	params.command_count = r_entry.templates.size();
	params.flags = (_gdr_spatial_stage_ready() ? 1u : 0u) | ((gdr_render_list_gpu_lod_active[p_render_list] && _gdr_spatial_stage_ready()) ? 2u : 0u);
	params.lod_distance_multiplier = p_params->lod_distance_multiplier;
	params.screen_mesh_lod_threshold = p_params->screen_mesh_lod_threshold;

	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_cull_pipeline);
	RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
	RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
	RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.command_count, 1, 1);
	RD::get_singleton()->compute_list_end();
	return true;
}

/**
 * See render_forward_clustered.h: returns a reusable indirect command
 * storage buffer for a render-list call slot.
 *
 * Purpose: Avoids per-call GPU allocations while allowing buffers to grow
 * with the number of merged indirect commands.
 * Parameters: p_slot - buffer slot index; p_required_bytes - minimum size.
 * Returns: A valid storage buffer RID with capacity >= p_required_bytes.
 * Side effects: May grow the buffer vectors, free the previous buffer and
 * create a new storage buffer.
 * Thread safety: Render-thread only; vectors are not locked.
 * Performance: O(1) fast path; 1.5x growth (min 4 KiB) on reallocation.
 * Limitations: Buffer contents are undefined after (re)creation; callers
 * must upload before use.
 */
RID RenderForwardClustered::_gdr_get_indirect_buffer(uint32_t p_slot, uint32_t p_required_bytes) {
	while (gdr_indirect_buffers.size() <= p_slot) {
		gdr_indirect_buffers.push_back(RID());
		gdr_indirect_buffer_capacities.push_back(0);
	}
	uint32_t capacity = gdr_indirect_buffer_capacities[p_slot];
	if (gdr_indirect_buffers[p_slot].is_valid() && capacity >= p_required_bytes) {
		return gdr_indirect_buffers[p_slot];
	}
	uint32_t new_capacity = capacity == 0 ? MAX(p_required_bytes, 4096u) : capacity;
	while (new_capacity < p_required_bytes) {
		new_capacity += MAX(new_capacity / 2u, 4096u);
	}
	if (gdr_indirect_buffers[p_slot].is_valid()) {
		RD::get_singleton()->free_rid(gdr_indirect_buffers[p_slot]);
	}
	gdr_indirect_buffers[p_slot] = RD::get_singleton()->storage_buffer_create(new_capacity, Vector<uint8_t>(), RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT);
	gdr_indirect_buffer_capacities[p_slot] = new_capacity;
	return gdr_indirect_buffers[p_slot];
}

/**
 * See render_forward_clustered.h: resolves material, shader and mesh surface
 * for one element.
 *
 * Purpose: Shared by direct and indirect paths so shadow/depth pass selection
 * and debug draw-mode overrides remain identical.
 * Parameters: p_surf - surface cache; p_shadow_pass - true for shadow passes;
 * r_material_uniform_set - output material uniform set; r_shader - output
 * shader data; r_mesh_surface - output opaque mesh surface pointer.
 * Returns: Nothing.
 * Side effects: Calls set_as_used() on the material in normal passes.
 * Thread safety: Render-thread only.
 * Performance: Inline; branch chain on pass mode and debug draw mode.
 * Limitations: p_surf and its owner must be alive.
 */
template <RenderForwardClustered::PassMode p_pass_mode>
_FORCE_INLINE_ void RenderForwardClustered::_resolve_element_material(const GeometryInstanceSurfaceDataCache *p_surf, bool p_shadow_pass, RID &r_material_uniform_set, SceneShaderForwardClustered::ShaderData *&r_shader, void *&r_mesh_surface) const {
	if (p_shadow_pass || p_pass_mode == PASS_MODE_DEPTH) { //regular depth pass can use these too
		r_material_uniform_set = p_surf->material_uniform_set_shadow;
		r_shader = p_surf->shader_shadow;
		r_mesh_surface = p_surf->surface_shadow;
		return;
	}

#ifdef DEBUG_ENABLED
	if (unlikely(get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_LIGHTING)) {
		r_material_uniform_set = scene_shader.default_material_uniform_set;
		r_shader = scene_shader.default_material_shader_ptr;
		r_mesh_surface = p_surf->surface;
		return;
	}
	if (unlikely(get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW)) {
		r_material_uniform_set = scene_shader.overdraw_material_uniform_set;
		r_shader = scene_shader.overdraw_material_shader_ptr;
		r_mesh_surface = p_surf->surface;
		return;
	}
	if (unlikely(get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS)) {
		r_material_uniform_set = scene_shader.debug_shadow_splits_material_uniform_set;
		r_shader = scene_shader.debug_shadow_splits_material_shader_ptr;
		r_mesh_surface = p_surf->surface;
		return;
	}
#endif

	r_material_uniform_set = p_surf->material_uniform_set;
	r_shader = p_surf->shader;
	p_surf->material->set_as_used();
	r_mesh_surface = p_surf->surface;
}

/**
 * See render_forward_clustered.h: determines the polygon cull variant for an
 * element.
 *
 * Purpose: Shared pass-mode/mirror/double-sided-shadow cull selection for
 * direct and indirect pipeline-key construction.
 * Parameters: p_surf - surface cache; p_params - render-list parameters.
 * Returns: CullVariant for the element.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Inline; compile-time pass-mode branches plus one mirror test.
 * Limitations: Requires p_surf and its owner to be valid.
 */
template <RenderForwardClustered::PassMode p_pass_mode>
_FORCE_INLINE_ SceneShaderForwardClustered::ShaderData::CullVariant RenderForwardClustered::_resolve_element_cull_variant(const GeometryInstanceSurfaceDataCache *p_surf, const RenderListParameters *p_params) const {
	// Material/SDF passes are always double sided; shadow passes may opt in.
	if constexpr (p_pass_mode == PASS_MODE_DEPTH_MATERIAL || p_pass_mode == PASS_MODE_SDF) {
		return SceneShaderForwardClustered::ShaderData::CULL_VARIANT_DOUBLE_SIDED;
	}
	if constexpr (p_pass_mode == PASS_MODE_SHADOW || p_pass_mode == PASS_MODE_SHADOW_DP) {
		if (p_surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS) {
			return SceneShaderForwardClustered::ShaderData::CULL_VARIANT_DOUBLE_SIDED;
		}
	}
	const bool mirror = p_surf->owner->mirror != p_params->reverse_cull;
	return mirror ? SceneShaderForwardClustered::ShaderData::CULL_VARIANT_REVERSED : SceneShaderForwardClustered::ShaderData::CULL_VARIANT_NORMAL;
}

/**
 * See render_forward_clustered.h: builds the shader specialization for an
 * element.
 *
 * Purpose: Shared specialization setup for direct and indirect paths.
 * Parameters: p_surf - surface cache; p_params - render-list parameters;
 * p_element_info - per-element light/LOD flags; r_specialization - output
 * specialization.
 * Returns: Nothing.
 * Side effects: Overwrites r_specialization.
 * Thread safety: Render-thread only.
 * Performance: Inline; scalar copies and flag tests.
 * Limitations: Forward-GI/lightmap selection for color passes is completed by
 * _build_element_pipeline_key().
 */
template <RenderForwardClustered::PassMode p_pass_mode>
_FORCE_INLINE_ void RenderForwardClustered::_build_element_specialization(const GeometryInstanceSurfaceDataCache *p_surf, const RenderListParameters *p_params, const RenderElementInfo &p_element_info, SceneShaderForwardClustered::ShaderSpecialization &r_specialization) const {
	r_specialization = p_params->base_specialization;
	r_specialization.multimesh = bool(p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH);
	r_specialization.multimesh_format_2d = bool(p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D);
	r_specialization.multimesh_has_color = bool(p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR);
	r_specialization.multimesh_has_custom_data = bool(p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA);
	r_specialization.material_feedback = p_params->use_material_feedback && p_surf->material->material_feedback_rid.is_valid();

	if constexpr (p_pass_mode == PASS_MODE_COLOR) {
		r_specialization.use_light_soft_shadows = p_element_info.uses_softshadow;
		r_specialization.use_light_projector = p_element_info.uses_projector;
		r_specialization.use_directional_soft_shadows = p_params->use_directional_soft_shadow;
		r_specialization.use_lightmap_specular = p_element_info.uses_lightmap_specular;
	}
}

/**
 * See render_forward_clustered.h: resolves the pipeline version enum for a
 * pass mode.
 *
 * Purpose: Keeps the pass-mode-to-version switch in one small helper used by
 * direct and indirect pipeline-key construction.
 * Parameters: p_params - render-list parameters (view_count).
 * Returns: PipelineVersion for the pass.
 * Side effects: May raise ERR_FAIL for invalid multiview combinations.
 * Thread safety: Render-thread only.
 * Performance: Inline; compile-time pass-mode switch.
 * Limitations: Invalid view/pass combinations report errors as before.
 */
template <RenderForwardClustered::PassMode p_pass_mode>
_FORCE_INLINE_ SceneShaderForwardClustered::PipelineVersion RenderForwardClustered::_resolve_pipeline_version(const RenderListParameters *p_params) const {
	if constexpr (p_pass_mode == PASS_MODE_COLOR) {
		return SceneShaderForwardClustered::PIPELINE_VERSION_COLOR_PASS;
	} else if constexpr (p_pass_mode == PASS_MODE_SHADOW || p_pass_mode == PASS_MODE_DEPTH) {
		return p_params->view_count > 1 ? SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_MULTIVIEW : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
	} else if constexpr (p_pass_mode == PASS_MODE_SHADOW_DP) {
		ERR_FAIL_COND_V_MSG(p_params->view_count > 1, SceneShaderForwardClustered::PIPELINE_VERSION_MAX, "Multiview not supported for shadow DP pass");
		return SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
	} else if constexpr (p_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS) {
		return p_params->view_count > 1 ? SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS;
	} else if constexpr (p_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI) {
		return p_params->view_count > 1 ? SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI;
	} else if constexpr (p_pass_mode == PASS_MODE_DEPTH_MATERIAL) {
		ERR_FAIL_COND_V_MSG(p_params->view_count > 1, SceneShaderForwardClustered::PIPELINE_VERSION_MAX, "Multiview not supported for material pass");
		return SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_MATERIAL;
	} else if constexpr (p_pass_mode == PASS_MODE_SDF) {
		// Note, SDF is prepared in world space, this shouldn't be a multiview buffer even when stereoscopic rendering is used.
		ERR_FAIL_COND_V_MSG(p_params->view_count > 1, SceneShaderForwardClustered::PIPELINE_VERSION_MAX, "Multiview not supported for SDF pass");
		return SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF;
	}
	return SceneShaderForwardClustered::PIPELINE_VERSION_MAX;
}

/**
 * See render_forward_clustered.h: builds the pipeline key, specialization and
 * cull mode for an element.
 *
 * Purpose: Combines the shared cull/specialization/version helpers and the
 * color-pass flags into a complete pipeline key for direct and indirect paths.
 * Parameters: p_surf - surface cache; p_shader - resolved shader;
 * p_params - render-list parameters; p_element_info - element flags/LOD;
 * p_framebuffer_format - target framebuffer format; r_pipeline_key - output
 * key; r_specialization - output shader specialization; r_cull_mode - output
 * polygon cull mode.
 * Returns: Nothing.
 * Side effects: May raise ERR_FAIL for invalid pass/view combinations.
 * Thread safety: Render-thread only.
 * Performance: Inline; called once per non-cached element.
 * Limitations: Does not resolve the pipeline; callers run the ubershader
 * fallback loop.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
_FORCE_INLINE_ void RenderForwardClustered::_build_element_pipeline_key(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, const RenderListParameters *p_params, const RenderElementInfo &p_element_info, RenderingDevice::FramebufferFormatID p_framebuffer_format, SceneShaderForwardClustered::ShaderData::PipelineKey &r_pipeline_key, SceneShaderForwardClustered::ShaderSpecialization &r_specialization, RD::PolygonCullMode &r_cull_mode) const {
	const SceneShaderForwardClustered::ShaderData::CullVariant cull_variant = _resolve_element_cull_variant<p_pass_mode>(p_surf, p_params);
	r_pipeline_key.primitive_type = p_surf->primitive;
	_build_element_specialization<p_pass_mode>(p_surf, p_params, p_element_info, r_specialization);

	// Color passes combine per-element lightmap/forward-GI flags with the
	// compile-time pass flags; other passes use no color-pass flags.
	r_pipeline_key.color_pass_flags = 0;
	if constexpr (p_pass_mode == PASS_MODE_COLOR) {
		if (p_element_info.uses_lightmap) {
			r_pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_LIGHTMAP;
		} else {
			r_specialization.use_forward_gi = p_element_info.uses_forward_gi;
		}
		if constexpr ((p_color_pass_flags & COLOR_PASS_FLAG_SEPARATE_SPECULAR) != 0) {
			r_pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR;
		}
		if constexpr ((p_color_pass_flags & COLOR_PASS_FLAG_MOTION_VECTORS) != 0) {
			r_pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
		}
		if constexpr ((p_color_pass_flags & COLOR_PASS_FLAG_TRANSPARENT) != 0) {
			r_pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
		}
		if constexpr ((p_color_pass_flags & COLOR_PASS_FLAG_MULTIVIEW) != 0) {
			r_pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MULTIVIEW;
		}
	}

	r_pipeline_key.version = _resolve_pipeline_version<p_pass_mode>(p_params);
	r_pipeline_key.framebuffer_format_id = p_framebuffer_format;
	r_pipeline_key.wireframe = p_params->force_wireframe;
	r_pipeline_key.ubershader = 0;
	r_cull_mode = p_shader->get_cull_mode_from_cull_variant(cull_variant);
}

/**
 * See render_forward_clustered.h: resolves vertex array/format, base vertex
 * and shared-array status for an element.
 *
 * Purpose: Wraps MeshStorage's batched/legacy lookup so both paths and the
 * GDR cacheability test use the same rules.
 * Parameters: p_surf - surface cache; p_mesh_surface - opaque surface;
 * p_input_mask - shader input mask; p_motion_vectors - motion-vector pass
 * flag; p_emulate_point_size - point-size emulation flag; r_vertex_array_rd
 * - output array; r_vertex_format - output format; r_base_vertex - output
 * base vertex; r_shared_vertex_array - output shared/stable flag.
 * Returns: Nothing.
 * Side effects: May populate MeshStorage caches and allocate GPU arrays.
 * Thread safety: Render-thread only.
 * Performance: Inline hot path; delegates to MeshStorage lookups.
 * Limitations: Requires valid mesh instance/surface ids.
 */
_FORCE_INLINE_ void RenderForwardClustered::_resolve_element_vertex_arrays(const GeometryInstanceSurfaceDataCache *p_surf, void *p_mesh_surface, uint64_t p_input_mask, bool p_motion_vectors, bool p_emulate_point_size, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format, uint32_t &r_base_vertex, bool &r_shared_vertex_array) const {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	r_base_vertex = 0;
	r_shared_vertex_array = false;
	if (p_surf->owner->mesh_instance.is_valid()) {
		mesh_storage->mesh_instance_surface_get_vertex_arrays_and_format(p_surf->owner->mesh_instance, p_surf->surface_index, p_input_mask, p_motion_vectors, p_emulate_point_size, r_vertex_array_rd, r_vertex_format, &r_base_vertex, &r_shared_vertex_array);
	} else {
		mesh_storage->mesh_surface_get_vertex_arrays_and_format(p_mesh_surface, p_input_mask, p_motion_vectors, p_emulate_point_size, r_vertex_array_rd, r_vertex_format);
		r_shared_vertex_array = true;
	}
}

/**
 * See render_forward_clustered.h: fills multimesh/particles motion-vector
 * push-constant offsets.
 *
 * Purpose: Shared push-constant setup for multimesh and particles owners.
 * Parameters: p_surf - surface cache; r_push_constant - push constants to
 * update in place.
 * Returns: Nothing.
 * Side effects: Queries storage singletons and writes offsets.
 * Thread safety: Render-thread only.
 * Performance: Inline; short flag branch.
 * Limitations: Owner data must be valid for multimesh/particles.
 */
_FORCE_INLINE_ void RenderForwardClustered::_update_motion_vector_offsets(const GeometryInstanceSurfaceDataCache *p_surf, SceneState::PushConstant &r_push_constant) const {
	if (p_surf->owner->base_flags & INSTANCE_DATA_FLAG_PARTICLES) {
		RendererRD::ParticlesStorage::get_singleton()->particles_get_instance_buffer_motion_vectors_offsets(p_surf->owner->data->base, r_push_constant.multimesh_motion_vectors_current_offset, r_push_constant.multimesh_motion_vectors_previous_offset);
	} else if (p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH) {
		RendererRD::MeshStorage::get_singleton()->_multimesh_get_motion_vectors_offsets(p_surf->owner->data->base, r_push_constant.multimesh_motion_vectors_current_offset, r_push_constant.multimesh_motion_vectors_previous_offset);
	} else {
		r_push_constant.multimesh_motion_vectors_current_offset = 0;
		r_push_constant.multimesh_motion_vectors_previous_offset = 0;
	}
}

/**
 * See render_forward_clustered.h: finalizes push-constant size and ubershader
 * fields.
 *
 * Purpose: Ensures direct and indirect paths upload identical push constants.
 * Parameters: p_pipeline_key - resolved pipeline key; p_specialization -
 * shader specialization; p_cull_mode - cull mode for ubershader constants;
 * r_push_constant - push constants to update; r_push_constant_size - output
 * byte size.
 * Returns: Nothing.
 * Side effects: Writes ubershader fields when the fallback pipeline is used.
 * Thread safety: Render-thread only.
 * Performance: Inline; two branches.
 * Limitations: Only call after successful pipeline resolution.
 */
_FORCE_INLINE_ void RenderForwardClustered::_finalize_push_constant(const SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, SceneState::PushConstant &r_push_constant, size_t &r_push_constant_size) const {
	if (p_pipeline_key.ubershader) {
		r_push_constant_size = sizeof(SceneState::PushConstant);
		r_push_constant.ubershader.specialization = p_specialization;
		r_push_constant.ubershader.constants = {};
		r_push_constant.ubershader.constants.cull_mode = p_cull_mode;
	} else {
		r_push_constant_size = sizeof(SceneState::PushConstant) - sizeof(SceneState::PushConstantUbershader);
	}
}

/**
 * See render_forward_clustered.h: computes draw instance count including
 * particle trail steps.
 *
 * Purpose: Shared instance-count calculation for direct draws and indirect
 * fallback items.
 * Parameters: p_surf - surface cache; p_element_info - element repeat count.
 * Returns: Number of instances to draw.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Inline; two branches.
 * Limitations: Particle trail owners need non-zero trail_steps.
 */
_FORCE_INLINE_ uint32_t RenderForwardClustered::_compute_draw_instance_count(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info) const {
	uint32_t instance_count = p_surf->owner->instance_count;
	if ((p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH) == 0 && instance_count <= 1) {
		instance_count = p_element_info.repeat;
	}
	if (p_surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_PARTICLE_TRAILS) {
		instance_count /= p_surf->owner->trail_steps;
	}
	return instance_count;
}

/**
 * See render_forward_clustered.h: computes the 64-bit GDR pass identity.
 *
 * Purpose: Distinguishes render passes that can reuse resolved draw state.
 * Parameters: p_framebuffer_format - target framebuffer format; p_params -
 * render-list parameters.
 * Returns: Hash identifying the pass configuration.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: ~12 murmur3 mixes once per indirect render-list call.
 * Limitations: Collisions only cause an extra cache miss; full key fields
 * are still compared.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
uint64_t RenderForwardClustered::_gdr_compute_pass_id(RenderingDevice::FramebufferFormatID p_framebuffer_format, const RenderListParameters *p_params) const {
	uint32_t h1 = hash_murmur3_one_32(uint32_t(p_pass_mode));
	h1 = hash_murmur3_one_32(p_color_pass_flags, h1);
	h1 = hash_murmur3_one_32(uint32_t(p_framebuffer_format), h1);
	h1 = hash_murmur3_one_32(p_params->reverse_cull ? 1u : 0u, h1);
	h1 = hash_murmur3_one_32(p_params->use_directional_soft_shadow ? 1u : 0u, h1);
	h1 = hash_murmur3_one_32(p_params->use_material_feedback ? 1u : 0u, h1);
	h1 = hash_murmur3_one_32(p_params->force_wireframe ? 1u : 0u, h1);
	h1 = hash_murmur3_one_32(p_params->view_count, h1);
	h1 = hash_murmur3_one_32(p_params->base_specialization.packed_0, h1);
	h1 = hash_murmur3_one_32(p_params->base_specialization.packed_1, h1);
	h1 = hash_murmur3_one_32(p_params->base_specialization.packed_2, h1);
#ifdef DEBUG_ENABLED
	h1 = hash_murmur3_one_32(uint32_t(get_debug_draw_mode()), h1);
#endif
	uint32_t h2 = hash_murmur3_one_32(uint32_t(p_params->uv_offset.x), 0);
	h2 = hash_murmur3_one_32(uint32_t(p_params->uv_offset.y), h2);
	return (uint64_t(h1) << 32) | uint64_t(h2);
}

/**
 * See render_forward_clustered.h: tests a surface's resolved GDR cache entry
 * against the current call's key fields.
 *
 * Purpose: Avoids repeating pipeline/vertex/uniform resolution for instances
 * sharing a frame-stable vertex array.
 * Parameters: p_cache - cached entry; p_pass_id - current pass identity;
 * p_element_info - current element flags/LOD; p_owner_flags - owner flag key;
 * p_mesh_cache_generation - surface cache generation; p_shader - current
 * shader; p_material_uniform_set - material set; p_xforms_uniform_set -
 * transforms set; p_map_version - pipeline map version.
 * Returns: true when valid and every key field matches.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Inline; short series of scalar compares.
 * Limitations: Callers must have already checked cacheability.
 */
_FORCE_INLINE_ bool RenderForwardClustered::_gdr_resolved_cache_matches(const GeometryInstanceSurfaceDataCache::GdrResolvedCache &p_cache, uint64_t p_pass_id, const RenderElementInfo &p_element_info, uint32_t p_owner_flags, uint64_t p_mesh_cache_generation, const SceneShaderForwardClustered::ShaderData *p_shader, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, uint32_t p_map_version) const {
	return p_cache.valid &&
			p_cache.pass_id == p_pass_id &&
			p_cache.element_info_value == (p_element_info.value & ~0xFFu) &&
			p_cache.owner_flags == p_owner_flags &&
			p_cache.mesh_cache_generation == p_mesh_cache_generation &&
			p_cache.shader == p_shader &&
			p_cache.material_uniform_set == p_material_uniform_set &&
			p_cache.xforms_uniform_set == p_xforms_uniform_set &&
			p_cache.map_version == p_map_version;
}

/**
 * See render_forward_clustered.h: writes a resolved draw state into a
 * surface's GDR cache entry.
 *
 * Purpose: Records resolved pipeline/vertex/uniform state for reuse. Only the
 * push-constant uv_offset is retained; base_index, motion-vector offsets and
 * ubershader fields are always zero for cached state.
 * Parameters: r_cache - entry to populate; p_pass_id, p_element_info,
 * p_owner_flags, p_mesh_cache_generation, p_shader, p_mesh_surface,
 * p_material_uniform_set, p_xforms_uniform_set, p_map_version - key fields;
 * p_vertex_array_rd, p_index_array_rd, p_pipeline_rd - resolved resources;
 * p_push_constant - push constants with per-instance fields cleared;
 * p_push_constant_size - byte size; p_base_vertex - base vertex;
 * p_index_count - draw index count; p_uses_time - shader TIME flag.
 * Returns: Nothing.
 * Side effects: Overwrites r_cache and marks it valid.
 * Thread safety: Render-thread only.
 * Performance: Inline; a handful of stores.
 * Limitations: Only for cacheable indexed elements (shared vertex array,
 * non-ubershader, single instance, valid index array and non-zero count);
 * non-indexed elements invalidate any previous cache entry and use the exact
 * fallback path.
 */
_FORCE_INLINE_ void RenderForwardClustered::_gdr_store_resolved_cache(GeometryInstanceSurfaceDataCache::GdrResolvedCache &r_cache, uint64_t p_pass_id, const RenderElementInfo &p_element_info, uint32_t p_owner_flags, uint64_t p_mesh_cache_generation, const SceneShaderForwardClustered::ShaderData *p_shader, void *p_mesh_surface, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, uint32_t p_map_version, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_pipeline_rd, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_index_count, bool p_uses_time) const {
	r_cache.valid = true;
	r_cache.shared_vertex_array = true;
	r_cache.uses_time = p_uses_time;
	r_cache.pass_id = p_pass_id;
	r_cache.mesh_cache_generation = p_mesh_cache_generation;
	r_cache.element_info_value = p_element_info.value & ~0xFFu;
	r_cache.owner_flags = p_owner_flags;
	r_cache.map_version = p_map_version;
	r_cache.shader = const_cast<SceneShaderForwardClustered::ShaderData *>(p_shader);
	r_cache.mesh_surface = p_mesh_surface;
	r_cache.material_uniform_set = p_material_uniform_set;
	r_cache.xforms_uniform_set = p_xforms_uniform_set;
	r_cache.vertex_array_rd = p_vertex_array_rd;
	r_cache.index_array_rd = p_index_array_rd;
	r_cache.pipeline_rd = p_pipeline_rd;
	r_cache.uv_offset = p_push_constant.uv_offset;
	r_cache.push_constant_size = p_push_constant_size;
	r_cache.base_vertex = p_base_vertex;
	r_cache.index_count = p_index_count;
}

/**
 * See render_forward_clustered.h: tries the fast resolved-cache path.
 *
 * Purpose: Validates a cached eligible element and appends its indirect
 * command directly, avoiding the generic GdrElementState setup and material
 * resolution path. This keeps animated render lists fast when LOD changes
 * invalidate the persistent full-list command stream but per-surface state
 * remains cached.
 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
 * p_params - render-list parameters; p_pass_id - current pass identity;
 * p_element_index - element index; p_element_offset - render-list element
 * offset; p_shadow_pass - true for shadow passes; r_uses_time - output TIME
 * shader flag.
 * Returns: true when the element was appended via the fast path.
 * Side effects: Marks the material used and appends to scratch command/draw
 * vectors on a hit.
 * Thread safety: Render-thread only.
 * Performance: Inline; skips struct initialization and material resolution.
 * Limitations: Normal debug draw mode only; cacheable shared-vertex-array,
 * indexed, non-ubershader elements only.
 */
template <RenderForwardClustered::PassMode p_pass_mode>
_FORCE_INLINE_ bool RenderForwardClustered::_gdr_try_fast_cached_element(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_element_index, uint32_t p_element_offset, bool p_shadow_pass, bool &r_uses_time) {
#ifdef DEBUG_ENABLED
	if (unlikely(get_debug_draw_mode() != RSE::VIEWPORT_DEBUG_DRAW_DISABLED)) {
		return false;
	}
#endif
	GeometryInstanceSurfaceDataCache::GdrResolvedCache &cache = p_surf->gdr_cache[p_pass_mode == PASS_MODE_COLOR ? 0 : 1];
	if (!cache.valid || cache.pass_id != p_pass_id || cache.element_info_value != (p_element_info.value & ~0xFFu)) {
		return false;
	}
	const bool use_shadow_material = p_shadow_pass || p_pass_mode == PASS_MODE_DEPTH;
	if (use_shadow_material) {
		if (cache.shader != p_surf->shader_shadow || cache.mesh_surface != p_surf->surface_shadow || cache.material_uniform_set != p_surf->material_uniform_set_shadow) {
			return false;
		}
	} else {
		if (cache.shader != p_surf->shader || cache.mesh_surface != p_surf->surface || cache.material_uniform_set != p_surf->material_uniform_set) {
			return false;
		}
	}
	if (cache.xforms_uniform_set != p_surf->gdr_desc_xforms_uniform_set) {
		return false;
	}
	const uint32_t owner_flags_key = p_surf->gdr_desc_owner_flags |
			((p_params->use_material_feedback && p_surf->gdr_desc_material_feedback_valid) ? (1u << 17) : 0u);
	if (cache.owner_flags != owner_flags_key) {
		return false;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (cache.mesh_cache_generation != mesh_storage->mesh_surface_get_cache_generation(cache.mesh_surface)) {
		return false;
	}
	if (cache.map_version != cache.shader->pipeline_hash_map.get_map_version()) {
		return false;
	}

	// Cache hit: resolve the element's index array/count (LOD-dependent).
	// Reject non-indexed surfaces before marking the material used or appending
	// an indirect item; the generic path submits them as exact non-indexed
	// fallback draws.
	RID index_array_rd;
	uint32_t draw_index_count = 0;
	if (gdr_gpu_lod_build && cache.mesh_surface != nullptr && mesh_storage->mesh_surface_has_gpu_lod(cache.mesh_surface)) {
		index_array_rd = mesh_storage->mesh_surface_get_gpu_lod_index_array(cache.mesh_surface);
		draw_index_count = mesh_storage->mesh_surface_get_gpu_lod_base_index_count(cache.mesh_surface);
	} else {
		index_array_rd = mesh_storage->mesh_surface_get_index_array(cache.mesh_surface, p_element_info.lod_index);
		draw_index_count = mesh_storage->mesh_surface_get_lod_index_count(cache.mesh_surface, p_element_info.lod_index);
	}
	// Non-indexed surfaces have no valid index array and a zero index count.
	// They must stay on the exact non-indexed fallback path; emitting an
	// indirect run here would replay as an indexed draw using a stale index
	// array bound by an earlier item.
	if (!index_array_rd.is_valid() || draw_index_count == 0) {
		return false;
	}
	// Cache hit: mirror _resolve_element_material's usage mark and append the
	// indirect command with the cached per-element fields. GPU LOD streams
	// bind the combined index array and let cull.glsl pick the element's level
	// into first_index/index_count.
	p_surf->material->set_as_used();
	r_uses_time = cache.uses_time;
	SceneState::PushConstant pc = SceneState::PushConstant();
	pc.uv_offset = cache.uv_offset;
	const uint32_t base_index = p_element_index + p_element_offset;
	const bool is_multimesh = (p_surf->gdr_desc_owner_flags & INSTANCE_DATA_FLAG_MULTIMESH) != 0;
	const uint32_t draw_instance_count = _compute_draw_instance_count(p_surf, p_element_info);
	_gdr_append_indirect_item(cache.pipeline_rd, cache.vertex_array_rd, index_array_rd, cache.material_uniform_set, cache.xforms_uniform_set, pc, cache.push_constant_size, cache.base_vertex, draw_index_count, draw_instance_count, base_index, p_element_index, p_element_info.repeat, is_multimesh);
	return true;
}

/**
 * See render_forward_clustered.h: tries the GDR indirect pipeline caches for a
 * resolved key hash.
 *
 * Purpose: Separates cache probing (shared thread-local cache plus per-surface
 * two-entry cache) from the ubershader fallback loop.
 * Parameters: p_surf - surface cache; p_shader - shader data; p_pipeline_hash
 * - key hash; p_map_version - pipeline map version; r_pipeline_rd - output
 * pipeline.
 * Returns: true on a cache hit; false on a miss.
 * Side effects: Promotes a shared-cache hit into the per-surface cache and may
 * swap the two per-surface entries.
 * Thread safety: Render-thread only; shared cache is thread_local.
 * Performance: O(1); two-to-three entry comparisons.
 * Limitations: Does not create pipelines; callers handle misses.
 */
bool RenderForwardClustered::_gdr_try_pipeline_cache_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, uint32_t p_pipeline_hash, uint32_t p_map_version, RID &r_pipeline_rd) {
	GeometryInstanceSurfaceDataCache::PipelineCacheEntry *cache_entries = p_surf->pipeline_cache;

	// Shared direct-mapped cache: thousands of instances of the same surface
	// resolve to the same pipeline. The per-surface cache would miss once per
	// instance on the first pass.
	const uint32_t shared_slot = (p_pipeline_hash ^ uint32_t(reinterpret_cast<uintptr_t>(p_shader) >> 4)) & 255u;
	GdrSharedPipelineCacheEntry &shared = gdr_shared_pipeline_cache[shared_slot];
	if (shared.hash == p_pipeline_hash && shared.shader == p_shader && shared.map_version == p_map_version && shared.pipeline_rd.is_valid()) {
		r_pipeline_rd = shared.pipeline_rd;
		cache_entries[1] = cache_entries[0];
		cache_entries[0].shader = p_shader;
		cache_entries[0].hash = p_pipeline_hash;
		cache_entries[0].map_version = p_map_version;
		cache_entries[0].pipeline_rd = r_pipeline_rd;
		return true;
	}

	// Per-surface two-entry cache (most recent and previous pass configs).
	if (cache_entries[0].hash == p_pipeline_hash && cache_entries[0].shader == p_shader && cache_entries[0].map_version == p_map_version && cache_entries[0].pipeline_rd.is_valid()) {
		r_pipeline_rd = cache_entries[0].pipeline_rd;
		return true;
	}
	if (cache_entries[1].hash == p_pipeline_hash && cache_entries[1].shader == p_shader && cache_entries[1].map_version == p_map_version && cache_entries[1].pipeline_rd.is_valid()) {
		r_pipeline_rd = cache_entries[1].pipeline_rd;
		const GeometryInstanceSurfaceDataCache::PipelineCacheEntry tmp = cache_entries[1];
		cache_entries[1] = cache_entries[0];
		cache_entries[0] = tmp;
		return true;
	}
	return false;
}

/**
 * See render_forward_clustered.h: stores a newly created pipeline in the GDR
 * indirect caches.
 *
 * Purpose: Updates both the per-surface two-entry cache and the shared
 * thread-local cache after a pipeline hash-map lookup succeeds.
 * Parameters: p_surf - surface cache; p_shader - shader data; p_pipeline_hash
 * - key hash; p_map_version - map version; p_pipeline_rd - resolved pipeline.
 * Returns: Nothing.
 * Side effects: Overwrites cache entries.
 * Thread safety: Render-thread only; shared cache is thread_local.
 * Performance: O(1); a few stores.
 * Limitations: Call only with a valid pipeline.
 */
void RenderForwardClustered::_gdr_store_pipeline_cache_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, uint32_t p_pipeline_hash, uint32_t p_map_version, const RID &p_pipeline_rd) {
	GeometryInstanceSurfaceDataCache::PipelineCacheEntry *cache_entries = p_surf->pipeline_cache;
	cache_entries[1] = cache_entries[0];
	cache_entries[0].shader = p_shader;
	cache_entries[0].hash = p_pipeline_hash;
	cache_entries[0].map_version = p_map_version;
	cache_entries[0].pipeline_rd = p_pipeline_rd;

	const uint32_t shared_slot = (p_pipeline_hash ^ uint32_t(reinterpret_cast<uintptr_t>(p_shader) >> 4)) & 255u;
	GdrSharedPipelineCacheEntry &shared = gdr_shared_pipeline_cache[shared_slot];
	shared.shader = p_shader;
	shared.hash = p_pipeline_hash;
	shared.map_version = p_map_version;
	shared.pipeline_rd = p_pipeline_rd;
	gdr_render_state_generation++;
}

/**
 * See render_forward_clustered.h: resolves the GDR indirect pipeline using the
 * shared thread-local cache and per-surface two-entry cache.
 *
 * Purpose: Centralizes the indirect pipeline lookup/ubershader fallback so
 * thousands of instances resolve the pipeline once.
 * Parameters: p_surf - surface cache; p_shader - shader data; p_pipeline_key
 * - key to resolve (ubershader advanced by fallback); p_specialization -
 * shader specialization; p_cull_mode - polygon cull mode;
 * p_emulate_point_size - emulation flag; p_mesh_surface - opaque surface;
 * r_pipeline_rd - resolved pipeline; r_resolved_pipeline_rd - pipeline for the
 * resolved key; r_vertex_array_rd - output array; r_base_vertex - output base
 * vertex; r_shared_vertex_array - output shared flag; r_ubershader - output
 * fallback flag.
 * Returns: true when a valid pipeline resolved.
 * Side effects: May update per-surface and thread-local shared caches and
 * allocate GPU pipelines/vertex arrays.
 * Thread safety: Render-thread only; shared cache is thread_local.
 * Performance: Hot path on cache miss; O(1) shared cache hit after the first
 * instance per shader/pipeline.
 * Limitations: Caller must not cache state when r_ubershader is true.
 */
bool RenderForwardClustered::_gdr_resolve_pipeline_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, bool p_emulate_point_size, void *p_mesh_surface, RID &r_pipeline_rd, RID &r_resolved_pipeline_rd, RID &r_vertex_array_rd, uint32_t &r_base_vertex, bool &r_shared_vertex_array, bool &r_ubershader) {
	GodotProfileZone("render_list::lookup_pipeline_indirect");
	const uint32_t ubershader_iterations = 2;
	bool pipeline_valid = false;
	while (p_pipeline_key.ubershader < ubershader_iterations) {
		// 1. Resolve the vertex input layout and vertex array for this level.
		RD::VertexFormatID vertex_format = -1;
		const bool pipeline_motion_vectors = p_pipeline_key.color_pass_flags & SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
		const uint64_t input_mask = p_shader->get_vertex_input_mask(p_pipeline_key.version, p_pipeline_key.color_pass_flags, p_pipeline_key.ubershader);
		_resolve_element_vertex_arrays(p_surf, p_mesh_surface, input_mask, pipeline_motion_vectors, p_emulate_point_size, r_vertex_array_rd, vertex_format, r_base_vertex, r_shared_vertex_array);
		p_pipeline_key.vertex_format_id = vertex_format;

		// 2. Specialize the key for normal or ubershader fallback pipelines.
		if (p_pipeline_key.ubershader) {
			p_pipeline_key.shader_specialization = {};
			p_pipeline_key.cull_mode = RD::POLYGON_CULL_DISABLED;
		} else {
			p_pipeline_key.shader_specialization = p_specialization;
			p_pipeline_key.cull_mode = p_cull_mode;
		}
		const uint32_t pipeline_hash = p_pipeline_key.hash();
		const uint32_t map_version = p_shader->pipeline_hash_map.get_map_version();

		// 3. Probe the GDR caches, then create the pipeline on a miss.
		if (_gdr_try_pipeline_cache_indirect(p_surf, p_shader, pipeline_hash, map_version, r_pipeline_rd)) {
			r_resolved_pipeline_rd = r_pipeline_rd;
			pipeline_valid = true;
			break;
		}
		RSE::PipelineSource pipeline_source = p_pipeline_key.ubershader ? RSE::PIPELINE_SOURCE_DRAW : RSE::PIPELINE_SOURCE_SPECIALIZATION;
		r_pipeline_rd = p_shader->pipeline_hash_map.get_pipeline(p_pipeline_key, pipeline_hash, p_pipeline_key.ubershader, pipeline_source);
		if (r_pipeline_rd.is_valid()) {
			_gdr_store_pipeline_cache_indirect(p_surf, p_shader, pipeline_hash, map_version, r_pipeline_rd);
			r_resolved_pipeline_rd = r_pipeline_rd;
			pipeline_valid = true;
			break;
		}
		p_pipeline_key.ubershader++;
	}
	r_ubershader = p_pipeline_key.ubershader != 0;
	return pipeline_valid;
}

/**
 * See render_forward_clustered.h: appends an indirect-capable element,
 * merging it into the previous indirect run when state matches.
 *
 * Purpose: Builds multi-draw indirect command runs while preserving order.
 * Parameters: p_pipeline_rd - resolved pipeline; p_vertex_array_rd,
 * p_index_array_rd - bound arrays; p_material_uniform_set,
 * p_xforms_uniform_set - uniform sets; p_push_constant - push constants with
 * per-instance fields cleared; p_push_constant_size - byte size;
 * p_base_vertex - base vertex; p_draw_index_count - index count;
 * p_instance_count - instance count; p_first_instance - push constant
 * base_index for the command.
 * Returns: Nothing.
 * Side effects: Appends to gdr_indirect_commands and/or gdr_draw_items.
 * Thread safety: Render-thread only; scratch vectors are renderer-owned.
 * Performance: O(1); compares against the last queued item only.
 * Limitations: Caller must verify element eligibility.
 */
void RenderForwardClustered::_gdr_append_indirect_item(const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_draw_index_count, uint32_t p_instance_count, uint32_t p_first_instance, uint32_t p_element_index, uint32_t p_repeat, bool p_is_multimesh) {
	GdrIndirectCommand cmd;
	cmd.index_count = p_draw_index_count;
	cmd.instance_count = p_instance_count;
	cmd.first_index = 0;
	cmd.vertex_offset = (int32_t)p_base_vertex;
	// Regular MultiMesh batches draw every visible instance from instance 0.
	// The base_index encoding applies only to repeated single-instance mesh
	// elements; using a nonzero first_instance on a MultiMesh offsets its
	// transform buffer lookup and drops the batch.
	cmd.first_instance = p_is_multimesh ? 0u : p_first_instance;

	GdrCullCommandTemplate tmpl;
	if (gdr_build_cull_templates) {
		tmpl.index_count = p_draw_index_count;
		tmpl.instance_count = p_instance_count;
		tmpl.first_index = 0;
		tmpl.vertex_offset = (int32_t)p_base_vertex;
		tmpl.first_instance = cmd.first_instance;
		tmpl.element_index = p_element_index;
		tmpl.repeat = p_repeat;
		tmpl.pad = 0;
		gdr_cull_templates.push_back(tmpl);
	}

	if (!p_is_multimesh && !gdr_draw_items.is_empty()) {
		GdrDrawItem &last = gdr_draw_items[gdr_draw_items.size() - 1];
		if ((last.flags & GDR_ITEM_INDIRECT_RUN) &&
				last.pipeline_rd == p_pipeline_rd &&
				last.vertex_array_rd == p_vertex_array_rd &&
				last.index_array_rd == p_index_array_rd &&
				last.material_uniform_set == p_material_uniform_set &&
				last.xforms_uniform_set == p_xforms_uniform_set &&
				last.push_constant_size == p_push_constant_size &&
				memcmp(&last.push_constant, &p_push_constant, p_push_constant_size) == 0) {
			gdr_indirect_commands.push_back(cmd);
			last.indirect_command_count++;
			return;
		}
	}

	GdrDrawItem item;
	item.flags = GDR_ITEM_INDIRECT_RUN;
	item.pipeline_rd = p_pipeline_rd;
	item.vertex_array_rd = p_vertex_array_rd;
	item.index_array_rd = p_index_array_rd;
	item.material_uniform_set = p_material_uniform_set;
	item.xforms_uniform_set = p_xforms_uniform_set;
	item.push_constant = p_push_constant;
	item.push_constant_size = p_push_constant_size;
	item.indirect_first_command = gdr_indirect_commands.size();
	item.indirect_command_count = 1;
	gdr_indirect_commands.push_back(cmd);
	gdr_draw_items.push_back(item);
}

/**
 * See render_forward_clustered.h: appends a non-indirect fallback draw item.
 *
 * Purpose: Preserves exact draw semantics for ineligible elements.
 * Parameters: p_pipeline_rd, p_vertex_array_rd, p_index_array_rd,
 * p_material_uniform_set, p_xforms_uniform_set - resolved state;
 * p_push_constant, p_push_constant_size - push constants; p_base_vertex -
 * base vertex; p_vertex_count - vertex count; p_instance_count - instance
 * count; p_flags - GdrDrawItemFlags; p_multimesh_indirect_buffer,
 * p_indirect_offset - multimesh indirect source when flagged.
 * Returns: Nothing.
 * Side effects: Appends to gdr_draw_items.
 * Thread safety: Render-thread only.
 * Performance: O(1); one push_back.
 * Limitations: Flags must match provided data.
 */
void RenderForwardClustered::_gdr_append_fallback_item(const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_vertex_count, uint32_t p_instance_count, uint8_t p_flags, const RID &p_multimesh_indirect_buffer, uint32_t p_indirect_offset) {
	GdrDrawItem item;
	item.pipeline_rd = p_pipeline_rd;
	item.vertex_array_rd = p_vertex_array_rd;
	item.index_array_rd = p_index_array_rd;
	item.material_uniform_set = p_material_uniform_set;
	item.xforms_uniform_set = p_xforms_uniform_set;
	item.push_constant = p_push_constant;
	item.push_constant_size = p_push_constant_size;
	item.base_vertex = p_base_vertex;
	item.vertex_count = p_vertex_count;
	item.instance_count = p_instance_count;
	item.flags = p_flags;
	item.multimesh_indirect_buffer = p_multimesh_indirect_buffer;
	item.indirect_offset = p_indirect_offset;
	gdr_draw_items.push_back(item);
}

/**
 * See render_forward_clustered.h: binds state for one queued GDR draw item.
 *
 * Purpose: Deduplicates redundant bind calls between consecutive items in
 * the indirect replay loop.
 * Parameters: p_draw_list - target draw list; p_item - item to bind;
 * p_prev_pipeline_rd, p_prev_vertex_array_rd, p_prev_index_array_rd,
 * p_prev_material_uniform_set, p_prev_xforms_uniform_set - last bound state,
 * updated in place.
 * Returns: Nothing.
 * Side effects: Emits RenderingDevice bind commands and updates trackers.
 * Thread safety: Render-thread only.
 * Performance: O(1); skips redundant binds.
 * Limitations: Validates the material and transforms uniform sets before
 * binding.
 */
void RenderForwardClustered::_gdr_bind_draw_item_state(RenderingDevice::DrawListID p_draw_list, const GdrDrawItem &p_item, RID &p_prev_pipeline_rd, RID &p_prev_vertex_array_rd, RID &p_prev_index_array_rd, RID &p_prev_material_uniform_set, RID &p_prev_xforms_uniform_set) {
	if (p_prev_vertex_array_rd != p_item.vertex_array_rd) {
		RD::get_singleton()->draw_list_bind_vertex_array(p_draw_list, p_item.vertex_array_rd);
		p_prev_vertex_array_rd = p_item.vertex_array_rd;
	}
	if (p_prev_index_array_rd != p_item.index_array_rd) {
		if (p_item.index_array_rd.is_valid()) {
			RD::get_singleton()->draw_list_bind_index_array(p_draw_list, p_item.index_array_rd);
		}
		p_prev_index_array_rd = p_item.index_array_rd;
	}
	if (p_item.pipeline_rd.is_valid() && p_prev_pipeline_rd != p_item.pipeline_rd) {
		RD::get_singleton()->draw_list_bind_render_pipeline(p_draw_list, p_item.pipeline_rd);
		p_prev_pipeline_rd = p_item.pipeline_rd;
	}
	if (p_item.xforms_uniform_set.is_valid() && p_prev_xforms_uniform_set != p_item.xforms_uniform_set) {
		if (RD::get_singleton()->uniform_set_is_valid(p_item.xforms_uniform_set)) {
			RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, p_item.xforms_uniform_set, TRANSFORMS_UNIFORM_SET);
		}
		p_prev_xforms_uniform_set = p_item.xforms_uniform_set;
	}
	if (p_item.material_uniform_set != p_prev_material_uniform_set) {
		if (p_item.material_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(p_item.material_uniform_set)) {
			RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, p_item.material_uniform_set, MATERIAL_UNIFORM_SET);
		}
		p_prev_material_uniform_set = p_item.material_uniform_set;
	}
}

/**
 * See render_forward_clustered.h: uploads queued indirect commands to the
 * reusable slot buffer.
 *
 * Purpose: Separates the single command-buffer upload from draw replay.
 * Parameters: p_buffer_slot - reusable buffer slot; r_indirect_buffer - output
 * valid buffer RID (invalid when there are no commands).
 * Returns: Nothing.
 * Side effects: May grow/recreate the slot buffer and uploads
 * gdr_indirect_commands.
 * Thread safety: Render-thread only.
 * Performance: One buffer_update per render-list call with commands.
 * Limitations: No-op upload when gdr_indirect_commands is empty.
 */
void RenderForwardClustered::_gdr_upload_command_array(uint32_t p_buffer_slot, const LocalVector<GdrIndirectCommand> &p_commands, RID &r_indirect_buffer) {
	r_indirect_buffer = RID();
	if (p_commands.is_empty()) {
		return;
	}
	const uint32_t indirect_bytes = p_commands.size() * sizeof(GdrIndirectCommand);
	r_indirect_buffer = _gdr_get_indirect_buffer(p_buffer_slot, indirect_bytes);
	RD::get_singleton()->buffer_update(r_indirect_buffer, 0, indirect_bytes, p_commands.ptr(), true);
}

void RenderForwardClustered::_gdr_upload_indirect_commands(uint32_t p_buffer_slot, RID &r_indirect_buffer) {
	_gdr_upload_command_array(p_buffer_slot, gdr_indirect_commands, r_indirect_buffer);
}

/**
 * See render_forward_clustered.h: replays one queued GDR draw item.
 *
 * Purpose: Splits per-item draw submission (merged multi-draw indirect, single
 * indirect or fallback) from the replay loop.
 * Parameters: p_draw_list - target draw list; p_item - queued item;
 * p_indirect_buffer - uploaded indirect command buffer (valid when the item
 * is an indirect run).
 * Returns: Nothing.
 * Side effects: Records push-constant and draw commands into p_draw_list.
 * Thread safety: Render-thread only.
 * Performance: O(1); one draw call or indirect run.
 * Limitations: Bind state must already be set by _gdr_bind_draw_item_state().
 */
void RenderForwardClustered::_gdr_submit_draw_item(RenderingDevice::DrawListID p_draw_list, const GdrDrawItem &p_item, const RID &p_indirect_buffer, bool p_force_indirect) {
	// Indirect runs: a merged run uses one multi-draw call; a single command
	// falls back to draw_base_vertex to avoid indirect dispatch overhead unless
	// GPU culling writes instance counts into the command buffer.
	if (p_item.flags & GDR_ITEM_INDIRECT_RUN) {
		if (p_force_indirect) {
			// Regular meshes carry their element base in cmd.first_instance and
			// keep push-constant base_index at 0. MultiMesh commands keep
			// first_instance at 0 (transform-buffer index) and preserve the
			// scene-instance index in push_constant.base_index.
			SceneState::PushConstant pc = p_item.push_constant;
			RD::get_singleton()->draw_list_set_push_constant(p_draw_list, &pc, p_item.push_constant_size);
			RD::get_singleton()->draw_list_draw_indirect(p_draw_list, true, p_indirect_buffer, p_item.indirect_first_command * sizeof(GdrIndirectCommand), p_item.indirect_command_count, sizeof(GdrIndirectCommand));
			return;
		}
		if (p_item.indirect_command_count >= 2) {
			SceneState::PushConstant pc = p_item.push_constant;
			RD::get_singleton()->draw_list_set_push_constant(p_draw_list, &pc, p_item.push_constant_size);
			RD::get_singleton()->draw_list_draw_indirect(p_draw_list, true, p_indirect_buffer, p_item.indirect_first_command * sizeof(GdrIndirectCommand), p_item.indirect_command_count, sizeof(GdrIndirectCommand));
		} else {
			const GdrIndirectCommand &cmd = gdr_indirect_commands[p_item.indirect_first_command];
			SceneState::PushConstant pc = p_item.push_constant;
			pc.base_index = p_item.push_constant.base_index + cmd.first_instance;
			RD::get_singleton()->draw_list_set_push_constant(p_draw_list, &pc, p_item.push_constant_size);
			RD::get_singleton()->draw_list_draw_base_vertex(p_draw_list, true, cmd.instance_count, 0, 0, cmd.vertex_offset);
		}
		return;
	}

	// Exact fallbacks for ineligible elements.
	SceneState::PushConstant pc = p_item.push_constant;
	RD::get_singleton()->draw_list_set_push_constant(p_draw_list, &pc, p_item.push_constant_size);
	if (p_item.flags & GDR_ITEM_EMULATE_POINT_SIZE) {
		RD::get_singleton()->draw_list_draw(p_draw_list, false, p_item.vertex_count, p_item.instance_count * 6);
	} else if (p_item.flags & GDR_ITEM_MULTIMESH_INDIRECT) {
		RD::get_singleton()->draw_list_draw_indirect(p_draw_list, p_item.index_array_rd.is_valid(), p_item.multimesh_indirect_buffer, p_item.indirect_offset, 1, 0);
	} else {
		RD::get_singleton()->draw_list_draw_base_vertex(p_draw_list, p_item.index_array_rd.is_valid(), p_item.instance_count, 0, 0, (int32_t)p_item.base_vertex);
	}
}

/**
 * See render_forward_clustered.h: uploads queued indirect commands and replays
 * all queued GDR draw items.
 *
 * Purpose: Performs the single command-buffer upload and ordered replay
 * (merged multi-draw indirect runs, single indirect draws and exact fallback
 * draws).
 * Parameters: p_draw_list - target draw list; p_buffer_slot - reusable
 * indirect buffer slot.
 * Returns: Nothing.
 * Side effects: Uploads gdr_indirect_commands and records bind/draw commands.
 * Thread safety: Render-thread only.
 * Performance: One upload per call; replay linear in queued items.
 * Limitations: Must be called after the element loop and before submission;
 * no-op when no items were queued.
 */
void RenderForwardClustered::_gdr_submit_draw_items(RenderingDevice::DrawListID p_draw_list, const LocalVector<GdrDrawItem> &p_items, const RID &p_indirect_buffer, bool p_force_indirect) {
	if (p_items.is_empty()) {
		return;
	}
	RID prev_pipeline_rd;
	RID prev_vertex_array_rd;
	RID prev_index_array_rd;
	RID prev_material_uniform_set;
	RID prev_xforms_uniform_set;
	for (const GdrDrawItem &item : p_items) {
		_gdr_bind_draw_item_state(p_draw_list, item, prev_pipeline_rd, prev_vertex_array_rd, prev_index_array_rd, prev_material_uniform_set, prev_xforms_uniform_set);
		_gdr_submit_draw_item(p_draw_list, item, p_indirect_buffer, p_force_indirect);
	}
}

void RenderForwardClustered::_gdr_upload_and_submit(RenderingDevice::DrawListID p_draw_list, uint32_t p_buffer_slot) {
	if (gdr_draw_items.is_empty()) {
		return;
	}

	RID indirect_buffer;
	_gdr_upload_indirect_commands(p_buffer_slot, indirect_buffer);
	_gdr_submit_draw_items(p_draw_list, gdr_draw_items, indirect_buffer, false);
}

/**
 * See render_forward_clustered.h: binds the global scene, render-pass and
 * default-transform uniform sets.
 *
 * Purpose: Shared render-list prologue for direct and indirect paths.
 * Parameters: p_draw_list - target draw list; p_params - render-list
 * parameters supplying the render-pass uniform set.
 * Returns: Nothing.
 * Side effects: Records three uniform-set bind commands into p_draw_list.
 * Thread safety: Render-thread only.
 * Performance: Three RenderingDevice calls per render-list call.
 * Limitations: Must run before any element bind/draw commands.
 */
_FORCE_INLINE_ void RenderForwardClustered::_bind_global_render_state(RenderingDevice::DrawListID p_draw_list, const RenderListParameters *p_params) const {
	RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, render_base_uniform_set, SCENE_UNIFORM_SET);
	RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, p_params->render_pass_uniform_set, RENDER_PASS_UNIFORM_SET);
	RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, scene_shader.default_vec4_xform_uniform_set, TRANSFORMS_UNIFORM_SET);
}

/**
 * See render_forward_clustered.h: issues the initial two element prefetches
 * before a render loop.
 *
 * Purpose: Hides cache-miss latency of the first sorted elements; shared by
 * direct and indirect paths.
 * Parameters: p_params - render-list parameters; p_from_element /
 * p_to_element - element range.
 * Returns: Nothing.
 * Side effects: CPU cache prefetch hints only.
 * Thread safety: Render-thread only.
 * Performance: At most two prefetch instructions.
 * Limitations: None; out-of-range indices are guarded.
 */
_FORCE_INLINE_ void RenderForwardClustered::_prefetch_render_list_start(const RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) const {
	// Sorted elements point at unrelated surface/geometry-instance objects; a
	// two-step prefetch pipeline hides their cache-miss latency across setup and
	// lookup. Repeats simply prefetch the same/adjacent entries (harmless).
	if (p_from_element < p_to_element) {
		GODDEM_PREFETCH_T0(p_params->elements[p_from_element]);
	}
	if (p_from_element + 1 < p_to_element) {
		GODDEM_PREFETCH_T0(p_params->elements[p_from_element + 1]);
	}
}

/**
 * See render_forward_clustered.h: resolves the direct-path pipeline for an
 * element.
 *
 * Purpose: Runs the original per-element ubershader fallback loop with the
 * per-surface pipeline cache and prev-shader/hash shortcut, keeping the direct
 * path independent of GDR cache state.
 * Parameters: p_surf - surface cache; p_shader - resolved shader;
 * p_pipeline_key - pipeline key (ubershader advanced by fallback);
 * p_specialization - shader specialization; p_cull_mode - polygon cull mode;
 * p_emulate_point_size - point-size emulation flag; p_mesh_surface - opaque
 * surface; p_prev_shader / p_prev_pipeline_hash - previous-pipeline shortcut
 * state updated on resolution; r_pipeline_rd - resolved pipeline;
 * r_vertex_array_rd - resolved vertex array; r_base_vertex - output base
 * vertex; r_shared_vertex_array - output shared-array flag.
 * Returns: true when a valid pipeline was resolved.
 * Side effects: May update the per-surface pipeline cache and previous
 * shader/hash state; may allocate GPU pipelines/vertex arrays.
 * Thread safety: Render-thread only.
 * Performance: Hot path; two-entry per-surface cache and prev-shader shortcut
 * avoid hash-map lookups.
 * Limitations: Does not finalize push constants or resolve the index array.
 */
bool RenderForwardClustered::_resolve_pipeline_direct(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, bool p_emulate_point_size, void *p_mesh_surface, SceneShaderForwardClustered::ShaderData *&p_prev_shader, uint32_t &p_prev_pipeline_hash, RID &r_pipeline_rd, RID &r_vertex_array_rd, uint32_t &r_base_vertex, bool &r_shared_vertex_array) {
	const uint32_t ubershader_iterations = 2;
	while (p_pipeline_key.ubershader < ubershader_iterations) {
		// 1. Resolve the vertex input layout and vertex array for this level.
		RD::VertexFormatID vertex_format = -1;
		const bool pipeline_motion_vectors = p_pipeline_key.color_pass_flags & SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
		const uint64_t input_mask = p_shader->get_vertex_input_mask(p_pipeline_key.version, p_pipeline_key.color_pass_flags, p_pipeline_key.ubershader);
		GodotProfileZone("render_list::lookup_vertex");
		_resolve_element_vertex_arrays(p_surf, p_mesh_surface, input_mask, pipeline_motion_vectors, p_emulate_point_size, r_vertex_array_rd, vertex_format, r_base_vertex, r_shared_vertex_array);
		p_pipeline_key.vertex_format_id = vertex_format;

		// 2. Specialize the key for normal or ubershader fallback pipelines.
		if (p_pipeline_key.ubershader) {
			p_pipeline_key.shader_specialization = {};
			p_pipeline_key.cull_mode = RD::POLYGON_CULL_DISABLED;
		} else {
			p_pipeline_key.shader_specialization = p_specialization;
			p_pipeline_key.cull_mode = p_cull_mode;
		}
		const uint32_t pipeline_hash = p_pipeline_key.hash();

		// 3. Same shader and key as the previous element: pipeline is bound.
		if (p_shader == p_prev_shader && pipeline_hash == p_prev_pipeline_hash) {
			return true;
		}

		// 4. Per-surface two-entry pipeline cache.
		const uint32_t map_version = p_shader->pipeline_hash_map.get_map_version();
		GeometryInstanceSurfaceDataCache::PipelineCacheEntry *cache_entries = p_surf->pipeline_cache;
		if (cache_entries[0].hash == pipeline_hash && cache_entries[0].shader == p_shader && cache_entries[0].map_version == map_version && cache_entries[0].pipeline_rd.is_valid()) {
			r_pipeline_rd = cache_entries[0].pipeline_rd;
			p_prev_shader = p_shader;
			p_prev_pipeline_hash = pipeline_hash;
			return true;
		}
		if (cache_entries[1].hash == pipeline_hash && cache_entries[1].shader == p_shader && cache_entries[1].map_version == map_version && cache_entries[1].pipeline_rd.is_valid()) {
			r_pipeline_rd = cache_entries[1].pipeline_rd;
			const GeometryInstanceSurfaceDataCache::PipelineCacheEntry tmp = cache_entries[1];
			cache_entries[1] = cache_entries[0];
			cache_entries[0] = tmp;
			p_prev_shader = p_shader;
			p_prev_pipeline_hash = pipeline_hash;
			return true;
		}

		// 5. Hash-map lookup; may create the pipeline on first use.
		RSE::PipelineSource pipeline_source = p_pipeline_key.ubershader ? RSE::PIPELINE_SOURCE_DRAW : RSE::PIPELINE_SOURCE_SPECIALIZATION;
		r_pipeline_rd = p_shader->pipeline_hash_map.get_pipeline(p_pipeline_key, pipeline_hash, p_pipeline_key.ubershader, pipeline_source);
		if (r_pipeline_rd.is_valid()) {
			cache_entries[1] = cache_entries[0];
			cache_entries[0].shader = p_shader;
			cache_entries[0].hash = pipeline_hash;
			cache_entries[0].map_version = map_version;
			cache_entries[0].pipeline_rd = r_pipeline_rd;
			p_prev_shader = p_shader;
			p_prev_pipeline_hash = pipeline_hash;
			return true;
		}
		p_pipeline_key.ubershader++;
	}
	return false;
}

/**
 * See render_forward_clustered.h: binds geometry, pipeline and uniform state
 * for a direct draw.
 *
 * Purpose: Deduplicates binds in the direct path while preserving its original
 * semantics (pipeline bound whenever non-null).
 * Parameters: p_draw_list - target draw list; p_pipeline_rd - pipeline RID;
 * p_vertex_array_rd / p_index_array_rd - geometry arrays;
 * p_material_uniform_set / p_xforms_uniform_set - uniform sets;
 * p_prev_vertex_array_rd, p_prev_index_array_rd,
 * p_prev_material_uniform_set, p_prev_xforms_uniform_set - last bound state
 * updated in place.
 * Returns: Nothing.
 * Side effects: Records bind commands and updates trackers.
 * Thread safety: Render-thread only.
 * Performance: O(1); skips redundant binds.
 * Limitations: Material uniform set validity is checked before binding.
 */
void RenderForwardClustered::_bind_direct_draw_state(RenderingDevice::DrawListID p_draw_list, const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, RID &p_prev_vertex_array_rd, RID &p_prev_index_array_rd, RID &p_prev_material_uniform_set, RID &p_prev_xforms_uniform_set) {
	if (p_prev_vertex_array_rd != p_vertex_array_rd) {
		RD::get_singleton()->draw_list_bind_vertex_array(p_draw_list, p_vertex_array_rd);
		p_prev_vertex_array_rd = p_vertex_array_rd;
	}
	if (p_prev_index_array_rd != p_index_array_rd) {
		if (p_index_array_rd.is_valid()) {
			RD::get_singleton()->draw_list_bind_index_array(p_draw_list, p_index_array_rd);
		}
		p_prev_index_array_rd = p_index_array_rd;
	}
	if (!p_pipeline_rd.is_null()) {
		RD::get_singleton()->draw_list_bind_render_pipeline(p_draw_list, p_pipeline_rd);
	}
	if (p_xforms_uniform_set.is_valid() && p_prev_xforms_uniform_set != p_xforms_uniform_set) {
		if (RD::get_singleton()->uniform_set_is_valid(p_xforms_uniform_set)) {
			RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, p_xforms_uniform_set, TRANSFORMS_UNIFORM_SET);
		}
		p_prev_xforms_uniform_set = p_xforms_uniform_set;
	}
	if (p_material_uniform_set != p_prev_material_uniform_set) {
		// Material may not have a uniform set.
		if (p_material_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(p_material_uniform_set)) {
			RD::get_singleton()->draw_list_bind_uniform_set(p_draw_list, p_material_uniform_set, MATERIAL_UNIFORM_SET);
		}
		p_prev_material_uniform_set = p_material_uniform_set;
	}
}

/**
 * See render_forward_clustered.h: records one direct draw command with its push
 * constants.
 *
 * Purpose: Handles point-size emulation, multimesh indirect and indexed/
 * non-indexed base-vertex draws exactly as the original direct path.
 * Parameters: p_draw_list - target draw list; p_surf - surface cache;
 * p_mesh_surface - opaque surface; p_element_info - element repeat count;
 * p_index_array_rd - bound index array; p_base_vertex - base vertex;
 * p_emulate_point_size - point-size emulation flag; p_push_constant /
 * p_push_constant_size - push constants to upload.
 * Returns: Nothing.
 * Side effects: Records a push-constant update and draw command; may emit a
 * warning for indirect draws with emulated point size.
 * Thread safety: Render-thread only.
 * Performance: O(1); one draw call.
 * Limitations: Must be called after pipeline/geometry/uniform binds.
 */
void RenderForwardClustered::_submit_direct_draw(RenderingDevice::DrawListID p_draw_list, const GeometryInstanceSurfaceDataCache *p_surf, void *p_mesh_surface, const RenderElementInfo &p_element_info, const RID &p_index_array_rd, uint32_t p_base_vertex, bool p_emulate_point_size, const SceneState::PushConstant &p_push_constant, size_t p_push_constant_size) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	SceneState::PushConstant push_constant = p_push_constant;
	RD::get_singleton()->draw_list_set_push_constant(p_draw_list, &push_constant, p_push_constant_size);

	const uint32_t instance_count = _compute_draw_instance_count(p_surf, p_element_info);
	const bool indirect = bool(p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT);

	if (p_emulate_point_size) {
		if (indirect) {
			WARN_PRINT("Indirect draws are not supported when emulating point size.");
		}
		RD::get_singleton()->draw_list_draw(p_draw_list, false, mesh_storage->mesh_surface_get_vertex_count(p_mesh_surface), instance_count * 6);
	} else if (indirect) {
		RD::get_singleton()->draw_list_draw_indirect(p_draw_list, p_index_array_rd.is_valid(), mesh_storage->_multimesh_get_command_buffer_rd_rid(p_surf->owner->data->base), p_surf->surface_index * sizeof(uint32_t) * mesh_storage->INDIRECT_MULTIMESH_COMMAND_STRIDE, 1, 0);
	} else {
		RD::get_singleton()->draw_list_draw_base_vertex(p_draw_list, p_index_array_rd.is_valid(), instance_count, 0, 0, (int32_t)p_base_vertex);
	}
}

/**
 * See render_forward_clustered.h: resolves all draw state for one element on
 * the GDR indirect path.
 *
 * Purpose: Splits the indirect loop body into a focused per-element setup
 * step: material/shader selection, cacheability check, resolved-cache hit or
 * uncached pipeline resolution.
 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
 * p_params - render-list parameters; p_pass_id - current pass identity;
 * p_element_index - element index in the render list; p_shadow_pass - true for
 * shadow passes; p_framebuffer_format - framebuffer format; r_state - output
 * state.
 * Returns: Nothing.
 * Side effects: May query storage singletons, resolve pipelines/vertex arrays
 * and update per-surface/shared pipeline caches.
 * Thread safety: Render-thread only.
 * Performance: Hot path; resolved-cache hits skip pipeline key construction
 * and resolution.
 * Limitations: Caller must have already filtered inclusion masks and
 * zero-instance owners.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
void RenderForwardClustered::_gdr_prepare_element_state(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_element_index, bool p_shadow_pass, RenderingDevice::FramebufferFormatID p_framebuffer_format, GdrElementState &r_state) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	r_state = GdrElementState();

	// 1. Seed push constants and resolve material/shader/surface.
	if constexpr (p_pass_mode == PASS_MODE_DEPTH_MATERIAL) {
		r_state.push_constant.uv_offset = Math::make_half_float(p_params->uv_offset.y) << 16;
		r_state.push_constant.uv_offset |= Math::make_half_float(p_params->uv_offset.x);
	}
	const uint32_t base_index = p_element_index + p_params->element_offset;
	r_state.push_constant.base_index = base_index;

	_resolve_element_material<p_pass_mode>(p_surf, p_shadow_pass, r_state.material_uniform_set, r_state.shader, r_state.mesh_surface);
	if (!r_state.mesh_surface) {
		return;
	}
	r_state.uses_time = r_state.shader->uses_time;

	// 2. Build the resolved-cache key and test for a cache hit.
	r_state.emulate_point_size = r_state.shader->uses_point_size && scene_shader.emulate_point_size;
	r_state.xforms_uniform_set = p_surf->owner->transforms_uniform_set;
	r_state.owner_flags_key =
			(p_surf->owner->mirror ? 1u : 0u) |
			(p_surf->owner->base_flags & (INSTANCE_DATA_FLAG_MULTIMESH | INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D | INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR | INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA | INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT | INSTANCE_DATA_FLAG_PARTICLES)) |
			((p_surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS) ? (1u << 16) : 0u) |
			((p_params->use_material_feedback && p_surf->material->material_feedback_rid.is_valid()) ? (1u << 17) : 0u);
	r_state.mesh_cache_generation = mesh_storage->mesh_surface_get_cache_generation(r_state.mesh_surface);
	r_state.map_version = r_state.shader->pipeline_hash_map.get_map_version();
	r_state.cacheable = !r_state.emulate_point_size &&
			!(p_surf->owner->base_flags & (INSTANCE_DATA_FLAG_MULTIMESH | INSTANCE_DATA_FLAG_PARTICLES | INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT)) &&
			p_surf->owner->instance_count <= 1;
	GeometryInstanceSurfaceDataCache::GdrResolvedCache &gdr_cache = p_surf->gdr_cache[p_pass_mode == PASS_MODE_COLOR ? 0 : 1];
	r_state.resolved_hit = r_state.cacheable && _gdr_resolved_cache_matches(gdr_cache, p_pass_id, p_element_info, r_state.owner_flags_key, r_state.mesh_cache_generation, r_state.shader, r_state.material_uniform_set, r_state.xforms_uniform_set, r_state.map_version);

	// 3. Cache hit fast path or full uncached resolution.
	if (r_state.resolved_hit) {
		_gdr_load_cached_element_state(gdr_cache, base_index, r_state);
		// LOD is not part of the cache key: resolve the current LOD's index
		// array and index count on the hit path so animated LOD changes hit.
		if (!r_state.emulate_point_size) {
			r_state.index_array_rd = mesh_storage->mesh_surface_get_index_array(gdr_cache.mesh_surface, p_element_info.lod_index);
			r_state.draw_index_count = mesh_storage->mesh_surface_get_lod_index_count(gdr_cache.mesh_surface, p_element_info.lod_index);
		}
		return;
	}
	_gdr_resolve_uncached_element_state<p_pass_mode, p_color_pass_flags>(p_surf, p_element_info, p_params, p_framebuffer_format, r_state);
}

/**
 * See render_forward_clustered.h: fills the element state from a matching
 * resolved-cache entry.
 *
 * Purpose: Fast path for cache hits; copies cached state and restores the
 * per-element base_index.
 * Parameters: p_cache - matching cache entry; p_base_index - current element
 * base_index; r_state - state to populate.
 * Returns: Nothing.
 * Side effects: Overwrites the output state fields.
 * Thread safety: Render-thread only.
 * Performance: Inline; a few copies.
 * Limitations: Call only after _gdr_resolved_cache_matches() returned true.
 */
void RenderForwardClustered::_gdr_load_cached_element_state(const GeometryInstanceSurfaceDataCache::GdrResolvedCache &p_cache, uint32_t p_base_index, GdrElementState &r_state) const {
	r_state.resolved_pipeline_rd = p_cache.pipeline_rd;
	r_state.vertex_array_rd = p_cache.vertex_array_rd;
	r_state.index_array_rd = p_cache.index_array_rd;
	r_state.base_vertex = p_cache.base_vertex;
	r_state.push_constant_size = p_cache.push_constant_size;
	r_state.push_constant = SceneState::PushConstant();
	r_state.push_constant.uv_offset = p_cache.uv_offset;
	r_state.push_constant.base_index = p_base_index;
	r_state.pipeline_valid = true;
	r_state.shared_vertex_array = p_cache.shared_vertex_array;
	r_state.draw_index_count = p_cache.index_count;
}

/**
 * See render_forward_clustered.h: resolves draw state for an element that
 * missed the resolved cache.
 *
 * Purpose: Builds the pipeline key, resolves the pipeline via the shared
 * cache/ubershader fallback, finalizes push constants and resolves the index
 * array and motion-vector offsets.
 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
 * p_params - render-list parameters; p_framebuffer_format - framebuffer
 * format; r_state - input material/shader/emulation state, populated with
 * resolved data on success.
 * Returns: Nothing; r_state.pipeline_valid indicates success.
 * Side effects: May allocate GPU pipelines/vertex arrays and update caches.
 * Thread safety: Render-thread only.
 * Performance: Hot path on cache miss; ubershader fallback loop.
 * Limitations: Requires material/shader/mesh_surface/emulate flags already
 * filled by _gdr_prepare_element_state().
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
void RenderForwardClustered::_gdr_resolve_uncached_element_state(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, RenderingDevice::FramebufferFormatID p_framebuffer_format, GdrElementState &r_state) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();

	// 1. Build the pipeline key and resolve the pipeline (with fallback).
	SceneShaderForwardClustered::ShaderData::PipelineKey pipeline_key;
	SceneShaderForwardClustered::ShaderSpecialization pipeline_specialization;
	RD::PolygonCullMode cull_mode = RD::POLYGON_CULL_DISABLED;
	_build_element_pipeline_key<p_pass_mode, p_color_pass_flags>(p_surf, r_state.shader, p_params, p_element_info, p_framebuffer_format, pipeline_key, pipeline_specialization, cull_mode);
	r_state.pipeline_valid = _gdr_resolve_pipeline_indirect(p_surf, r_state.shader, pipeline_key, pipeline_specialization, cull_mode, r_state.emulate_point_size, r_state.mesh_surface, r_state.pipeline_rd, r_state.resolved_pipeline_rd, r_state.vertex_array_rd, r_state.base_vertex, r_state.shared_vertex_array, r_state.ubershader);
	if (!r_state.pipeline_valid) {
		return;
	}

	// 2. Finalize push constants and resolve per-element index/motion data.
	size_t push_constant_size = 0;
	_finalize_push_constant(pipeline_key, pipeline_specialization, cull_mode, r_state.push_constant, push_constant_size);
	r_state.push_constant_size = (uint32_t)push_constant_size;
	if (!r_state.emulate_point_size) {
		r_state.index_array_rd = mesh_storage->mesh_surface_get_index_array(r_state.mesh_surface, p_element_info.lod_index);
	} else {
		r_state.index_array_rd = RID();
	}
	_update_motion_vector_offsets(p_surf, r_state.push_constant);
}

/**
 * See render_forward_clustered.h: updates the surface's GDR resolved cache and
 * compact opaque bin template from a resolved element state.
 *
 * Purpose: Stores reusable state for cacheable elements (and mirrors its static
 * draw fields into the one-cache-line opaque bin template with a folded
 * validation key) or invalidates a previously valid entry when the element is
 * no longer cacheable.
 * Parameters: p_surface - surface cache owning gdr_cache and
 * gdr_bin_template; p_pass_index - 0 color, 1 depth/other passes;
 * p_element_info - element flags/LOD; p_state - resolved element state;
 * p_pass_id - current pass identity; p_index_count - draw index count.
 * Returns: Nothing.
 * Side effects: Writes or invalidates gdr_cache[p_pass_index] and
 * gdr_bin_template[p_pass_index].
 * Thread safety: Render-thread only.
 * Performance: O(1); a few stores plus the validation-key fold.
 * Limitations: Call only after a cache miss so hits are not rewritten.
 */
void RenderForwardClustered::_gdr_update_resolved_cache(const GeometryInstanceSurfaceDataCache *p_surface, int p_pass_index, const RenderElementInfo &p_element_info, const GdrElementState &p_state, uint64_t p_pass_id, uint32_t p_index_count) const {
	GeometryInstanceSurfaceDataCache::GdrResolvedCache &r_cache = p_surface->gdr_cache[p_pass_index];
	GeometryInstanceSurfaceDataCache::GdrOpaqueBinTemplate &r_template = p_surface->gdr_bin_template[p_pass_index];
	if (p_state.cacheable && p_state.shared_vertex_array && !p_state.ubershader && p_state.index_array_rd.is_valid() && p_index_count > 0) {
		SceneState::PushConstant cache_pc = p_state.push_constant;
		cache_pc.base_index = 0;
		cache_pc.multimesh_motion_vectors_current_offset = 0;
		cache_pc.multimesh_motion_vectors_previous_offset = 0;
		cache_pc.ubershader = {};
		_gdr_store_resolved_cache(r_cache, p_pass_id, p_element_info, p_state.owner_flags_key, p_state.mesh_cache_generation, p_state.shader, p_state.mesh_surface, p_state.material_uniform_set, p_state.xforms_uniform_set, p_state.map_version, p_state.vertex_array_rd, p_state.index_array_rd, p_state.resolved_pipeline_rd, cache_pc, p_state.push_constant_size, p_state.base_vertex, p_index_count, p_state.uses_time);

		// Mirror the static draw state into the compact opaque bin template so
		// bin construction only validates one key and copies one cache line.
		r_template.validation_key = _gdr_bin_validation_key(
				p_element_info.value & ~0xFFu,
				p_state.owner_flags_key & ~(1u << 17),
				p_state.xforms_uniform_set,
				p_state.shader,
				p_state.mesh_surface,
				p_state.material_uniform_set,
				p_state.mesh_cache_generation,
				p_state.map_version,
				p_state.emulate_point_size);
		r_template.pass_id = p_pass_id;
		r_template.pipeline_rd = p_state.resolved_pipeline_rd;
		r_template.vertex_array_rd = p_state.vertex_array_rd;
		r_template.material_uniform_set = p_state.material_uniform_set;
		r_template.base_vertex = p_state.base_vertex;
		r_template.push_constant_size = p_state.push_constant_size;
		r_template.uv_offset = p_state.push_constant.uv_offset;
		r_template.owner_flags = p_state.owner_flags_key;
		r_template.flags = GeometryInstanceSurfaceDataCache::GDR_BIN_TEMPLATE_VALID |
				(p_state.uses_time ? GeometryInstanceSurfaceDataCache::GDR_BIN_TEMPLATE_USES_TIME : 0u);
		return;
	}
	if (p_state.cacheable) {
		r_cache.valid = false;
		r_template.flags = 0;
	}
}

/**
 * See render_forward_clustered.h: queues one resolved element as an indirect
 * run or fallback draw item.
 *
 * Purpose: Chooses between merged multi-draw indirect submission and exact
 * fallback draws, and updates the resolved-state cache after a miss.
 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
 * p_state - resolved element state; p_element_index - element index;
 * p_element_offset - render-list element offset; p_pass_id - current pass
 * identity.
 * Returns: Nothing.
 * Side effects: Appends to gdr_indirect_commands/gdr_draw_items and may update
 * the surface's GDR cache entry.
 * Thread safety: Render-thread only.
 * Performance: O(1); merges with the previous item when state matches.
 * Limitations: Call only when p_state.pipeline_valid is true.
 */
template <RenderForwardClustered::PassMode p_pass_mode>
void RenderForwardClustered::_gdr_queue_element_draw(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const GdrElementState &p_state, uint32_t p_element_index, uint32_t p_element_offset, uint64_t p_pass_id) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	const uint32_t base_index = p_element_index + p_element_offset;
	const bool owner_multimesh = (p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH) != 0;
	const bool owner_particles = (p_surf->owner->base_flags & INSTANCE_DATA_FLAG_PARTICLES) != 0;
	const bool owner_multimesh_indirect = (p_surf->owner->base_flags & INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT) != 0;
	const bool multimesh_indirect_draw = owner_multimesh && !owner_particles && !owner_multimesh_indirect;
	// A regular MultiMesh is one element that draws owner->instance_count
	// instances. It never merges via element repeat, so it can enter the
	// indirect command stream (one AABB cull and one GPU-selected LOD for the
	// whole batch, matching CPU MultiMesh culling/LOD) as long as its draw
	// instance count is carried in the command template.
	const bool eligible = p_state.index_array_rd.is_valid() && !p_state.emulate_point_size &&
			!owner_particles && !owner_multimesh_indirect &&
			(p_surf->owner->instance_count <= 1 || multimesh_indirect_draw);

	uint32_t draw_index_count = p_state.draw_index_count;
	if (eligible) {
		// Indirect run: clear per-element fields so consecutive compatible
		// elements merge into one multi-draw indirect call. MultiMesh keeps
		// base_index as its scene-instance index while its transform-buffer
		// lookup uses gl_InstanceIndex starting at 0.
		SceneState::PushConstant pc = p_state.push_constant;
		pc.base_index = multimesh_indirect_draw ? p_state.push_constant.base_index : 0;
		pc.multimesh_motion_vectors_current_offset = 0;
		pc.multimesh_motion_vectors_previous_offset = 0;
		RID index_array_rd = p_state.index_array_rd;
		if (!p_state.resolved_hit) {
			draw_index_count = mesh_storage->mesh_surface_get_lod_index_count(p_state.mesh_surface, p_element_info.lod_index);
		}
		if (gdr_gpu_lod_build && p_state.mesh_surface != nullptr && mesh_storage->mesh_surface_has_gpu_lod(p_state.mesh_surface)) {
			// GPU LOD streams bind the combined index buffer and let the
			// culling shader select the level's index range per element.
			index_array_rd = mesh_storage->mesh_surface_get_gpu_lod_index_array(p_state.mesh_surface);
			draw_index_count = mesh_storage->mesh_surface_get_gpu_lod_base_index_count(p_state.mesh_surface);
		}
		const uint32_t draw_instance_count = _compute_draw_instance_count(p_surf, p_element_info);
		_gdr_append_indirect_item(p_state.resolved_pipeline_rd, p_state.vertex_array_rd, index_array_rd, p_state.material_uniform_set, p_state.xforms_uniform_set, pc, p_state.push_constant_size, p_state.base_vertex, draw_index_count, draw_instance_count, base_index, p_element_index, p_element_info.repeat, multimesh_indirect_draw);
	} else {
		if (gdr_gpu_lod_build && p_state.mesh_surface != nullptr && mesh_storage->mesh_surface_has_lod(p_state.mesh_surface)) {
			// A LOD-bearing element would freeze its CPU LOD in the cached
			// stream; flag it so the caller falls back to the exact path.
			gdr_lod_stream_unsafe = true;
		}
		// Exact fallback for ineligible elements (multimesh, particles,
		// point-size emulation, non-indexed or multi-instance draws).
		uint8_t flags = 0;
		RID multimesh_indirect_buffer;
		uint32_t indirect_offset = 0;
		if (p_state.emulate_point_size) {
			flags |= GDR_ITEM_EMULATE_POINT_SIZE;
			if (owner_multimesh_indirect) {
				WARN_PRINT("Indirect draws are not supported when emulating point size.");
			}
		}
		if (owner_multimesh_indirect) {
			flags |= GDR_ITEM_MULTIMESH_INDIRECT;
			multimesh_indirect_buffer = mesh_storage->_multimesh_get_command_buffer_rd_rid(p_surf->owner->data->base);
			indirect_offset = p_surf->surface_index * sizeof(uint32_t) * mesh_storage->INDIRECT_MULTIMESH_COMMAND_STRIDE;
		}
		_gdr_append_fallback_item(p_state.resolved_pipeline_rd, p_state.vertex_array_rd, p_state.index_array_rd, p_state.material_uniform_set, p_state.xforms_uniform_set, p_state.push_constant, p_state.push_constant_size, p_state.base_vertex, mesh_storage->mesh_surface_get_vertex_count(p_state.mesh_surface), _compute_draw_instance_count(p_surf, p_element_info), flags, multimesh_indirect_buffer, indirect_offset);
	}

	if (!p_state.resolved_hit) {
		const int pass_index = p_pass_mode == PASS_MODE_COLOR ? 0 : 1;
		_gdr_update_resolved_cache(p_surf, pass_index, p_element_info, p_state, p_pass_id, draw_index_count);
	}
}

/**
 * See render_forward_clustered.h: render-list entry point that selects the
 * direct or GDR indirect implementation once per call.
 *
 * Purpose: Keeps the rendering-mode decision at a single boundary so inner
 * loops do not re-evaluate global GDR settings.
 * Parameters: p_draw_list - target draw list; p_framebuffer_Format -
 * framebuffer format; p_params - render-list parameters; p_from_element /
 * p_to_element - element range to render.
 * Returns: Nothing.
 * Side effects: Delegates to the selected path, which records draws and may
 * request a redraw.
 * Thread safety: Render-thread only.
 * Performance: Inline; one O(1) mode check.
 * Limitations: The selected path stays fixed for the whole call.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
_FORCE_INLINE_ void RenderForwardClustered::_render_list_template(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_Format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) {
	if (_gdr_use_indirect_draw(p_from_element, p_to_element)) {
		_render_list_indirect<p_pass_mode, p_color_pass_flags>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
	} else {
		_render_list_direct<p_pass_mode, p_color_pass_flags>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
	}
}

/**
 * See render_forward_clustered.h: direct (original Forward+) render-list
 * implementation.
 *
 * Purpose: Preserves Godot's direct per-element draw submission path when GDR
 * indirect rendering is disabled or ineligible.
 * Parameters: p_draw_list - target draw list; p_framebuffer_format -
 * framebuffer format; p_params - render-list parameters; p_from_element /
 * p_to_element - element range to render.
 * Returns: Nothing.
 * Side effects: Binds state and records draws; may request a redraw when
 * TIME-using shaders are drawn.
 * Thread safety: Render-thread only.
 * Performance: Hot path; template-specialized on pass mode and color flags.
 * Limitations: None; reference implementation and CPU fallback.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
void RenderForwardClustered::_render_list_direct(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) {
	GodotProfileZone("RenderForwardClustered::_render_list_direct");
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	RD::DrawListID draw_list = p_draw_list;

	_bind_global_render_state(draw_list, p_params);

	RID prev_material_uniform_set;
	RID prev_vertex_array_rd;
	RID prev_index_array_rd;
	RID prev_xforms_uniform_set;
	SceneShaderForwardClustered::ShaderData *prev_shader = nullptr;
	uint32_t prev_pipeline_hash = 0;
	const bool shadow_pass = (p_pass_mode == PASS_MODE_SHADOW) || (p_pass_mode == PASS_MODE_SHADOW_DP);

	SceneState::PushConstant push_constant;
	if constexpr (p_pass_mode == PASS_MODE_DEPTH_MATERIAL) {
		push_constant.uv_offset = Math::make_half_float(p_params->uv_offset.y) << 16;
		push_constant.uv_offset |= Math::make_half_float(p_params->uv_offset.x);
	} else {
		push_constant.uv_offset = 0;
	}

	bool should_request_redraw = false;
	_prefetch_render_list_start(p_params, p_from_element, p_to_element);

	for (uint32_t i = p_from_element; i < p_to_element; i++) {
		// Prefetch the next sorted elements to hide cache-miss latency.
		if (i + 2 < p_to_element) {
			GODDEM_PREFETCH_T0(p_params->elements[i + 2]);
		}
		if (i + 1 < p_to_element) {
			GODDEM_PREFETCH_T0(p_params->elements[i + 1]->owner);
		}
		GodotProfileZoneGroupedFirst(_render_element_zone, "render_list::setup");
		const GeometryInstanceSurfaceDataCache *surf = p_params->elements[i];
		const RenderElementInfo &element_info = p_params->element_info[i];

		// Skip surfaces excluded from this color pass or with no instances.
		if (p_pass_mode == PASS_MODE_COLOR && surf->color_pass_inclusion_mask && (p_color_pass_flags & surf->color_pass_inclusion_mask) == 0) {
			continue;
		}
		if (surf->owner->instance_count == 0) {
			continue;
		}

		push_constant.base_index = i + p_params->element_offset;

		// Resolve material, shader and mesh surface for this element.
		RID material_uniform_set;
		SceneShaderForwardClustered::ShaderData *shader = nullptr;
		void *mesh_surface = nullptr;
		_resolve_element_material<p_pass_mode>(surf, shadow_pass, material_uniform_set, shader, mesh_surface);
		if (!mesh_surface) {
			continue;
		}
		if (shader->uses_time) {
			should_request_redraw = true;
		}

		// Build the pipeline key and resolve the pipeline.
		const bool emulate_point_size = shader->uses_point_size && scene_shader.emulate_point_size;
		SceneShaderForwardClustered::ShaderData::PipelineKey pipeline_key;
		SceneShaderForwardClustered::ShaderSpecialization pipeline_specialization;
		RD::PolygonCullMode cull_mode = RD::POLYGON_CULL_DISABLED;
		_build_element_pipeline_key<p_pass_mode, p_color_pass_flags>(surf, shader, p_params, element_info, p_framebuffer_format, pipeline_key, pipeline_specialization, cull_mode);

		RID pipeline_rd;
		RID vertex_array_rd;
		uint32_t base_vertex = 0;
		bool shared_vertex_array = false;
		GodotProfileZoneGrouped(_render_element_zone, "render_list::lookup");
		if (_resolve_pipeline_direct(surf, shader, pipeline_key, pipeline_specialization, cull_mode, emulate_point_size, mesh_surface, prev_shader, prev_pipeline_hash, pipeline_rd, vertex_array_rd, base_vertex, shared_vertex_array)) {
			GodotProfileZoneGrouped(_render_element_zone, "render_list::bind");

			// Resolve the index array for this LOD (unless emulating point size).
			RID index_array_rd;
			if (!emulate_point_size) {
				index_array_rd = mesh_storage->mesh_surface_get_index_array(mesh_surface, element_info.lod_index);
			}
			_bind_direct_draw_state(draw_list, pipeline_rd, vertex_array_rd, index_array_rd, material_uniform_set, surf->owner->transforms_uniform_set, prev_vertex_array_rd, prev_index_array_rd, prev_material_uniform_set, prev_xforms_uniform_set);

			_update_motion_vector_offsets(surf, push_constant);
			size_t push_constant_size = 0;
			_finalize_push_constant(pipeline_key, pipeline_specialization, cull_mode, push_constant, push_constant_size);

			GodotProfileZoneGrouped(_render_element_zone, "render_list::draw");
			_submit_direct_draw(draw_list, surf, mesh_surface, element_info, index_array_rd, base_vertex, emulate_point_size, push_constant, push_constant_size);
		}

		i += element_info.repeat - 1; // skip equal elements
	}

	// Make the actual redraw request.
	if (should_request_redraw) {
		RenderingServerDefault::redraw_request();
	}
}

/**
 * See render_forward_clustered.h: builds the GDR indirect draw list.
 *
 * Purpose: Shared per-element resolved-state loop for the cached and
 * non-cached Stage 1 indirect paths. Fills the scratch draw items, indirect
 * commands and culling templates in render order.
 * Parameters: p_framebuffer_format - target framebuffer format; p_params -
 * render-list parameters; p_pass_id - current pass identity; p_from_element /
 * p_to_element - element range to render.
 * Returns: true when any drawn shader uses TIME and a redraw is requested.
 * Side effects: Populates scratch vectors and may update per-surface resolved
 * caches/pipeline caches.
 * Thread safety: Render-thread only.
 * Performance: Hot path; cache hits skip pipeline key construction.
 * Limitations: Scratch vectors must be cleared by the caller.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
bool RenderForwardClustered::_gdr_build_indirect_render_list(RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element) {
	const bool shadow_pass = (p_pass_mode == PASS_MODE_SHADOW) || (p_pass_mode == PASS_MODE_SHADOW_DP);
	bool should_request_redraw = false;
	_prefetch_render_list_start(p_params, p_from_element, p_to_element);

	for (uint32_t i = p_from_element; i < p_to_element; i++) {
		// Prefetch the next sorted elements to hide cache-miss latency.
		if (i + 2 < p_to_element) {
			GODDEM_PREFETCH_T0(p_params->elements[i + 2]);
		}
		if (i + 1 < p_to_element) {
			GODDEM_PREFETCH_T0(p_params->elements[i + 1]->owner);
		}

		const GeometryInstanceSurfaceDataCache *surf = p_params->elements[i];
		const RenderElementInfo &element_info = p_params->element_info[i];

		// Skip surfaces excluded from this color pass or with no instances.
		if (p_pass_mode == PASS_MODE_COLOR && surf->color_pass_inclusion_mask && (p_color_pass_flags & surf->color_pass_inclusion_mask) == 0) {
			continue;
		}
		if (surf->gdr_desc_instance_empty) {
			continue;
		}

		// Fast path for resolved-cache hits: append the indirect command
		// directly without the generic element-state setup.
		bool fast_uses_time = false;
		if (_gdr_try_fast_cached_element<p_pass_mode>(surf, element_info, p_params, p_pass_id, i, p_params->element_offset, shadow_pass, fast_uses_time)) {
			if (fast_uses_time) {
				should_request_redraw = true;
			}
			i += element_info.repeat - 1;
			continue;
		}

		// Resolve element state (resolved-cache hit or full resolution).
		GdrElementState state;
		_gdr_prepare_element_state<p_pass_mode, p_color_pass_flags>(surf, element_info, p_params, p_pass_id, i, shadow_pass, p_framebuffer_format, state);
		if (!state.mesh_surface) {
			continue;
		}
		if (state.uses_time) {
			should_request_redraw = true;
		}
		if (state.pipeline_valid) {
			_gdr_queue_element_draw<p_pass_mode>(surf, element_info, state, i, p_params->element_offset, p_pass_id);
		}

		i += element_info.repeat - 1; // skip equal elements
	}
	return should_request_redraw;
}

/**
 * See render_forward_clustered.h: builds the indirect list from opaque bins.
 *
 * Purpose: Skips per-element surface validation and pointer chasing for the
 * opaque depth/color passes by consuming the compact per-element resolved
 * state captured during descriptor building, while preserving exact command
 * ordering, merging and fallback behaviour. Ineligible or stale entries use
 * the exact generic per-element resolver.
 * Parameters: p_framebuffer_format - target framebuffer format; p_params -
 * render-list parameters; p_pass_id - current pass identity; p_from_element /
 * p_to_element - element range; r_should_request_redraw - set when any drawn
 * shader uses TIME.
 * Returns: true when the command stream was built; false when the caller must
 * clear scratch vectors and use _gdr_build_indirect_render_list() for the list.
 * Side effects: Appends to gdr_draw_items/gdr_indirect_commands, marks
 * materials used and writes r_should_request_redraw.
 * Thread safety: Render-thread only.
 * Performance: Sequential compact-array scan; only fallback entries touch
 * surface pointers.
 * Limitations: Opaque list only, full range, PASS_MODE_COLOR or PASS_MODE_DEPTH
 * only.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
bool RenderForwardClustered::_gdr_build_indirect_render_list_from_bins(RenderingDevice::FramebufferFormatID p_framebuffer_format, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element, bool &r_should_request_redraw) {
	if constexpr (p_pass_mode != PASS_MODE_COLOR && p_pass_mode != PASS_MODE_DEPTH) {
		return false;
	}
	const int pass_index = p_pass_mode == PASS_MODE_COLOR ? 0 : 1;
	if (!_gdr_command_bins_ready() || !gdr_bin_available[pass_index]) {
		return false;
	}
	const RenderList &opaque_list = render_list[RENDER_LIST_OPAQUE];
	if (p_params->elements != opaque_list.elements.ptr() ||
			p_params->element_info != opaque_list.element_info.ptr() ||
			p_params->element_offset != 0u ||
			p_from_element != 0u ||
			p_to_element != opaque_list.elements.size() ||
			p_to_element != gdr_bin_entries[pass_index].size()) {
		return false;
	}

	const LocalVector<GdrBinEntry> &entries = gdr_bin_entries[pass_index];
	bool should_request_redraw = false;
	for (uint32_t i = p_from_element; i < p_to_element; i++) {
		const GdrBinEntry &entry = entries[i];
		if (entry.flags & GDR_BIN_SKIP) {
			continue;
		}
		const RenderElementInfo &element_info = p_params->element_info[i];

		// 1. Fast bin entry: validate only the pass-dependent fields, then append.
		bool use_entry = false;
		if (entry.flags & GDR_BIN_VALID) {
			const uint32_t expected_owner_flags = (entry.owner_flags & ~(1u << 17)) |
					((p_params->use_material_feedback && (entry.flags & GDR_BIN_FEEDBACK_VALID)) ? (1u << 17) : 0u);
			use_entry = entry.pass_id == p_pass_id && entry.owner_flags == expected_owner_flags;
		}
		if (use_entry) {
			if constexpr (p_pass_mode == PASS_MODE_COLOR) {
				if (entry.color_pass_inclusion_mask && (p_color_pass_flags & entry.color_pass_inclusion_mask) == 0) {
					continue;
				}
			}
			if (entry.flags & GDR_BIN_USES_TIME) {
				should_request_redraw = true;
			}
			entry.material->set_as_used();
			SceneState::PushConstant pc = {};
			pc.uv_offset = entry.uv_offset;
			const uint32_t repeat = element_info.repeat;
			const bool is_multimesh = (entry.owner_flags & INSTANCE_DATA_FLAG_MULTIMESH) != 0;
			if (is_multimesh) {
				pc.base_index = i;
			}
			const uint32_t draw_instance_count = _compute_draw_instance_count(p_params->elements[i], element_info);
			_gdr_append_indirect_item(entry.pipeline_rd, entry.vertex_array_rd, entry.index_array_rd, entry.material_uniform_set, entry.xforms_uniform_set, pc, entry.push_constant_size, entry.base_vertex, entry.index_count, draw_instance_count, i, i, repeat, is_multimesh);
			i += repeat - 1;
			continue;
		}

		// 2. Exact generic fallback for ineligible or stale entries.
		const GeometryInstanceSurfaceDataCache *surf = p_params->elements[i];
		if (p_pass_mode == PASS_MODE_COLOR && surf->color_pass_inclusion_mask && (p_color_pass_flags & surf->color_pass_inclusion_mask) == 0) {
			continue;
		}
		if (surf->gdr_desc_instance_empty) {
			continue;
		}
		GdrElementState state;
		_gdr_prepare_element_state<p_pass_mode, p_color_pass_flags>(surf, element_info, p_params, p_pass_id, i, false, p_framebuffer_format, state);
		if (!state.mesh_surface) {
			continue;
		}
		if (state.uses_time) {
			should_request_redraw = true;
		}
		if (state.pipeline_valid) {
			_gdr_queue_element_draw<p_pass_mode>(surf, element_info, state, i, p_params->element_offset, p_pass_id);
		}
		i += element_info.repeat - 1;
	}
	r_should_request_redraw = should_request_redraw;
	return true;
}

/**
 * See render_forward_clustered.h: submits a cached GDR render list.
 *
 * Purpose: Uploads command templates on rebuild, dispatches GPU culling/LOD
 * into a per-call command buffer and replays cached draw items. Falls back to
 * uploading cached CPU commands when GPU culling is not used; GPU-LOD streams
 * return false instead so the caller rebuilds through the exact path.
 * Parameters: p_draw_list - target draw list; p_params - render-list
 * parameters; r_entry - cache entry holding the stream; p_buffer_slot -
 * per-call indirect buffer slot; p_gpu_cull - whether to dispatch culling;
 * p_gpu_lod - whether the cached stream selects LOD on the GPU.
 * Returns: true when submitted (or empty); false when a GPU-LOD culling
 * dispatch could not run and the caller must fall back.
 * Side effects: Uploads buffers, records compute/draw commands and may request
 * a redraw unless returning false.
 * Thread safety: Render-thread only.
 * Performance: O(items) replay with no per-element resolution on cache hits.
 * Limitations: Requires a valid cache entry; GPU-LOD fallback requires the
 * caller's exact per-element path.
 */
bool RenderForwardClustered::_gdr_submit_cached_render_list(RenderingDevice::DrawListID p_draw_list, RenderListParameters *p_params, GdrRenderListCacheEntry &r_entry, uint32_t p_buffer_slot, bool p_gpu_cull, bool p_gpu_lod) {
	if (r_entry.draw_items.is_empty()) {
		if (r_entry.requests_redraw) {
			RenderingServerDefault::redraw_request();
		}
		return true;
	}

	RID output_buffer;
	bool force_indirect = false;
	const int rl_type = _gdr_find_render_list_type(p_params);
	if (p_gpu_cull && r_entry.has_indirect && rl_type >= 0) {
		if (_gdr_ensure_cull_template_buffer(r_entry, r_entry.templates.size())) {
			if (!r_entry.templates_uploaded) {
				_gdr_upload_cull_templates(r_entry);
			}
			output_buffer = _gdr_get_indirect_buffer(p_buffer_slot, r_entry.templates.size() * sizeof(GdrIndirectCommand));
			if (output_buffer.is_valid() && _gdr_dispatch_cull(rl_type, r_entry, p_params, output_buffer)) {
				force_indirect = true;
			}
		}
	}

	// If GPU culling did not run, upload the cached CPU commands into the
	// per-call buffer and submit them through the indirect path. GPU LOD
	// streams only carry combined index buffers and LOD0 counts in those
	// commands, so without the cull dispatch the caller must rebuild the list
	// through the exact per-element path instead.
	if (!force_indirect && !r_entry.indirect_commands.is_empty()) {
		if (p_gpu_lod) {
			return false;
		}
		_gdr_upload_command_array(p_buffer_slot, r_entry.indirect_commands, output_buffer);
		force_indirect = output_buffer.is_valid();
	}

	_gdr_submit_draw_items(p_draw_list, r_entry.draw_items, output_buffer, force_indirect);
	if (r_entry.requests_redraw) {
		RenderingServerDefault::redraw_request();
	}
	return true;
}

/**
 * See render_forward_clustered.h: indirect (GDR) render-list implementation.
 *
 * Purpose: Resolves per-element draw state (using the GDR resolved-state cache
 * and shared pipeline cache), queues indirect commands or exact fallback
 * items, and submits them in render order. With GPU culling enabled it reuses
 * a persistent command stream and dispatches GPU frustum culling.
 * Parameters: p_draw_list - target draw list; p_framebuffer_format -
 * framebuffer format; p_params - render-list parameters; p_from_element /
 * p_to_element - element range to render.
 * Returns: Nothing.
 * Side effects: Populates scratch/cache vectors, updates caches, uploads
 * indirect commands, records draws and may request a redraw.
 * Thread safety: Render-thread only.
 * Performance: Hot path; benefits from resolved-state, shared pipeline and
 * persistent render-list command caches; falls back to direct draws for
 * ineligible elements.
 * Limitations: Selected only when _gdr_use_indirect_draw() is true; output
 * must match the direct path exactly.
 */
template <RenderForwardClustered::PassMode p_pass_mode, uint32_t p_color_pass_flags>
void RenderForwardClustered::_render_list_indirect(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) {
	GodotProfileZone("RenderForwardClustered::_render_list_indirect");
	RD::DrawListID draw_list = p_draw_list;
	_bind_global_render_state(draw_list, p_params);

	// Per-call frame slot (reusable indirect buffer) and pass identity.
	const uint64_t gdr_frame = RSG::rasterizer->get_frame_number();
	if (gdr_frame != gdr_indirect_frame) {
		gdr_indirect_frame = gdr_frame;
		gdr_indirect_call_index = 0;
	}
	const uint32_t gdr_indirect_buffer_slot = gdr_indirect_call_index++;
	const uint64_t gdr_pass_id = _gdr_compute_pass_id<p_pass_mode, p_color_pass_flags>(p_framebuffer_format, p_params);

	const uint32_t element_count = p_to_element > p_from_element ? p_to_element - p_from_element : 0;
	const int rl_type = _gdr_find_render_list_type(p_params);
	const bool gdr_gpu_cull = _gdr_use_gpu_culling(element_count) &&
			p_params->gdr_frustum_valid &&
			rl_type >= 0 && rl_type != RENDER_LIST_SECONDARY &&
			gdr_render_list_signature_valid[rl_type] &&
			gdr_render_list_signature_stable[rl_type] &&
			gdr_render_list_signature_frame[rl_type] == gdr_frame;
	if (gdr_gpu_cull) {
		const bool gdr_gpu_lod = gdr_render_list_gpu_lod_active[rl_type];
		GdrRenderListCacheEntry *entry = _gdr_get_render_list_cache(rl_type, p_params, gdr_pass_id, p_from_element, p_to_element, gdr_render_list_signature[rl_type], gdr_render_state_generation);
		if (!entry->valid) {
			gdr_draw_items.clear();
			gdr_indirect_commands.clear();
			gdr_cull_templates.clear();
			gdr_build_cull_templates = true;
			gdr_gpu_lod_build = gdr_gpu_lod;
			gdr_lod_stream_unsafe = false;
			const bool should_request_redraw = _gdr_build_indirect_render_list<p_pass_mode, p_color_pass_flags>(p_framebuffer_format, p_params, gdr_pass_id, p_from_element, p_to_element);
			gdr_build_cull_templates = false;
			gdr_gpu_lod_build = false;
			if (gdr_lod_stream_unsafe) {
				// Safety net: a LOD-bearing element took the fallback item path,
				// so a GPU-LOD stream would freeze its LOD. Use the exact
				// per-element path this call and let the next frame's descriptor
				// build fall back to the full (unmasked) layout signature.
				gdr_render_list_gpu_lod_active[rl_type] = false;
				gdr_render_list_signature_stable[rl_type] = false;
				if (rl_type == RENDER_LIST_OPAQUE) {
					gdr_gpu_culling_scene_active = false;
				}
			} else {
				entry->draw_items = gdr_draw_items;
				entry->indirect_commands = gdr_indirect_commands;
				entry->templates = gdr_cull_templates;
				entry->requests_redraw = should_request_redraw;
				entry->has_indirect = !entry->indirect_commands.is_empty();
				entry->templates_uploaded = false;
				entry->valid = true;
				if (_gdr_submit_cached_render_list(draw_list, p_params, *entry, gdr_indirect_buffer_slot, true, gdr_gpu_lod)) {
					return;
				}
			}
		} else if (_gdr_submit_cached_render_list(draw_list, p_params, *entry, gdr_indirect_buffer_slot, true, gdr_gpu_lod)) {
			return;
		}
	}

	gdr_draw_items.clear();
	gdr_indirect_commands.clear();
	gdr_cull_templates.clear();
	gdr_build_cull_templates = false;
	bool should_request_redraw = false;
	bool bins_ok = _gdr_build_indirect_render_list_from_bins<p_pass_mode, p_color_pass_flags>(p_framebuffer_format, p_params, gdr_pass_id, p_from_element, p_to_element, should_request_redraw);
	if (!bins_ok) {
		gdr_draw_items.clear();
		gdr_indirect_commands.clear();
		gdr_cull_templates.clear();
		should_request_redraw = _gdr_build_indirect_render_list<p_pass_mode, p_color_pass_flags>(p_framebuffer_format, p_params, gdr_pass_id, p_from_element, p_to_element);
	}
	_gdr_upload_and_submit(draw_list, gdr_indirect_buffer_slot);

	// Make the actual redraw request.
	if (should_request_redraw) {
		RenderingServerDefault::redraw_request();
	}
}

void RenderForwardClustered::_render_list(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_Format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) {
	GodotProfileZone("RenderForwardClustered::_render_list");
	RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_RENDER_LIST);
	//use template for faster performance (pass mode comparisons are inlined)

	switch (p_params->pass_mode) {
#define VALID_FLAG_COMBINATION(f) \
	case f: { \
		_render_list_template<PASS_MODE_COLOR, f>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element); \
	} break;

		case PASS_MODE_COLOR: {
			switch (p_params->color_pass_flags) {
				VALID_FLAG_COMBINATION(0);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_TRANSPARENT);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MOTION_VECTORS);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_SEPARATE_SPECULAR);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MOTION_VECTORS);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_MULTIVIEW);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_MOTION_VECTORS);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS);
				VALID_FLAG_COMBINATION(COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS);
				default: {
					ERR_FAIL_MSG("Invalid color pass flag combination " + itos(p_params->color_pass_flags));
				}
			}

		} break;
		case PASS_MODE_SHADOW: {
			_render_list_template<PASS_MODE_SHADOW>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_SHADOW_DP: {
			_render_list_template<PASS_MODE_SHADOW_DP>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_DEPTH: {
			_render_list_template<PASS_MODE_DEPTH>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_DEPTH_NORMAL_ROUGHNESS: {
			_render_list_template<PASS_MODE_DEPTH_NORMAL_ROUGHNESS>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI: {
			_render_list_template<PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_DEPTH_MATERIAL: {
			_render_list_template<PASS_MODE_DEPTH_MATERIAL>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		case PASS_MODE_SDF: {
			_render_list_template<PASS_MODE_SDF>(p_draw_list, p_framebuffer_Format, p_params, p_from_element, p_to_element);
		} break;
		default: {
			// Unknown pass mode.
		} break;
	}
}

void RenderForwardClustered::_render_list_with_draw_list(RenderListParameters *p_params, RID p_framebuffer, BitField<RD::DrawFlags> p_draw_flags, const Vector<Color> &p_clear_color_values, float p_clear_depth_value, uint32_t p_clear_stencil_value, const Rect2 &p_region) {
	RD::FramebufferFormatID fb_format = RD::get_singleton()->framebuffer_get_format(p_framebuffer);
	p_params->framebuffer_format = fb_format;

	RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(p_framebuffer, p_draw_flags, p_clear_color_values, p_clear_depth_value, p_clear_stencil_value, p_region);
	_render_list(draw_list, fb_format, p_params, 0, p_params->element_count);
	RD::get_singleton()->draw_list_end();
}

uint32_t RenderForwardClustered::_setup_environment(const RenderDataRD *p_render_data, bool p_no_fog, const Size2i &p_screen_size, const Size2 &p_viewport_size, const Color &p_default_bg_color, bool p_opaque_render_buffers, bool p_apply_alpha_multiplier, bool p_pancake_shadows) {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	Ref<RenderSceneBuffersRD> rd = p_render_data->render_buffers;
	RID env = is_environment(p_render_data->environment) ? p_render_data->environment : RID();
	RID reflection_probe_instance = p_render_data->reflection_probe.is_valid() ? light_storage->reflection_probe_instance_get_probe(p_render_data->reflection_probe) : RID();

	// May do this earlier in RenderSceneRenderRD::render_scene
	uint32_t uniform_buffer_index = scene_state.used_uniform_buffer_count;
	++scene_state.used_uniform_buffer_count;

	if (uniform_buffer_index >= scene_state.uniform_buffers.size()) {
		uint32_t from = scene_state.uniform_buffers.size();
		scene_state.uniform_buffers.resize(uniform_buffer_index + 1);
		for (uint32_t i = from; i < scene_state.uniform_buffers.size(); i++) {
			scene_state.uniform_buffers[i] = p_render_data->scene_data->create_uniform_buffer();
		}
	}

	float luminance_multiplier = rd.is_valid() ? rd->get_luminance_multiplier() : 1.0;

	p_render_data->scene_data->update_ubo(scene_state.uniform_buffers[uniform_buffer_index], get_debug_draw_mode(), env, reflection_probe_instance, p_render_data->camera_attributes, p_pancake_shadows, p_screen_size, p_viewport_size, p_default_bg_color, luminance_multiplier, p_opaque_render_buffers, p_apply_alpha_multiplier);

	// now do implementation UBO

	scene_state.ubo.cluster_shift = Math::get_shift_from_power_of_2(p_render_data->cluster_size);
	scene_state.ubo.max_cluster_element_count_div_32 = p_render_data->cluster_max_elements / 32;
	{
		uint32_t cluster_screen_width = Math::division_round_up((uint32_t)p_screen_size.width, p_render_data->cluster_size);
		uint32_t cluster_screen_height = Math::division_round_up((uint32_t)p_screen_size.height, p_render_data->cluster_size);
		scene_state.ubo.cluster_type_size = cluster_screen_width * cluster_screen_height * (scene_state.ubo.max_cluster_element_count_div_32 + 32);
		scene_state.ubo.cluster_width = cluster_screen_width;
	}

	scene_state.ubo.gi_upscale_for_msaa = false;
	scene_state.ubo.volumetric_fog_enabled = false;

	if (rd.is_valid()) {
		if (rd->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED) {
			scene_state.ubo.gi_upscale_for_msaa = true;
		}

		if (rd->has_custom_data(RB_SCOPE_FOG)) {
			Ref<RendererRD::Fog::VolumetricFog> fog = rd->get_custom_data(RB_SCOPE_FOG);

			scene_state.ubo.volumetric_fog_enabled = true;
			float fog_end = fog->length;
			if (fog_end > 0.0) {
				scene_state.ubo.volumetric_fog_inv_length = 1.0 / fog_end;
			} else {
				scene_state.ubo.volumetric_fog_inv_length = 1.0;
			}

			float fog_detail_spread = fog->spread; //reverse lookup
			if (fog_detail_spread > 0.0) {
				scene_state.ubo.volumetric_fog_detail_spread = 1.0 / fog_detail_spread;
			} else {
				scene_state.ubo.volumetric_fog_detail_spread = 1.0;
			}
		}
	}

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
		scene_state.ubo.ss_effects_flags = 0;
	} else if (p_render_data->reflection_probe.is_null() && is_environment(p_render_data->environment)) {
		scene_state.ubo.ssao_ao_affect = environment_get_ssao_ao_channel_affect(p_render_data->environment);
		scene_state.ubo.ssao_light_affect = environment_get_ssao_direct_light_affect(p_render_data->environment);
		uint32_t ss_flags = 0;
		if (p_opaque_render_buffers) {
			ss_flags |= environment_get_ssao_enabled(p_render_data->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSAO : 0;
			ss_flags |= environment_get_ssil_enabled(p_render_data->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSIL : 0;
			ss_flags |= environment_get_ssr_enabled(p_render_data->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSR : 0;
			ss_flags |= bool(GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/contact_shadow/enabled")) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSCS : 0;

			if (rd.is_valid()) {
				Ref<RenderBufferDataForwardClustered> rb_data;
				if (rd->has_custom_data(RB_SCOPE_FORWARD_CLUSTERED)) {
					rb_data = rd->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
					ss_flags |= (rb_data.is_valid() && !rb_data->ss_effects_data.ssr.half_size) ? SCREEN_SPACE_EFFECTS_FLAGS_RESOLVE_SSR : 0;
				}
			}
		}
		scene_state.ubo.ss_effects_flags = ss_flags;
	} else {
		scene_state.ubo.ss_effects_flags = 0;
	}

	if (uniform_buffer_index >= scene_state.implementation_uniform_buffers.size()) {
		uint32_t from = scene_state.implementation_uniform_buffers.size();
		scene_state.implementation_uniform_buffers.resize(uniform_buffer_index + 1);
		for (uint32_t i = from; i < scene_state.implementation_uniform_buffers.size(); i++) {
			scene_state.implementation_uniform_buffers[i] = RD::get_singleton()->uniform_buffer_create(sizeof(SceneState::UBO));
		}
	}

	RD::get_singleton()->buffer_update(scene_state.implementation_uniform_buffers[uniform_buffer_index], 0, sizeof(SceneState::UBO), &scene_state.ubo);

	return uniform_buffer_index;
}

void RenderForwardClustered::SceneState::grow_instance_buffer(RenderListType p_render_list, uint32_t p_req_element_count, bool p_append) {
	if (p_req_element_count > 0) {
		if (instance_buffer[p_render_list].get_size(0u) < p_req_element_count * sizeof(SceneState::InstanceData)) {
			instance_buffer[p_render_list].uninit();
			uint32_t new_size = Math::nearest_power_of_2_templated(MAX(uint64_t(INSTANCE_DATA_BUFFER_MIN_SIZE), p_req_element_count));
			instance_buffer[p_render_list].set_storage_size(0u, new_size * sizeof(SceneState::InstanceData));
			curr_gpu_ptr[p_render_list] = nullptr;
		}

		const bool must_remap = instance_buffer[p_render_list].prepare_for_map(p_append);
		if (must_remap) {
			curr_gpu_ptr[p_render_list] = nullptr;
		}
	}
}

/**
 * Allocates a persistent instance metadata id and marks the instance dirty.
 *
 * Purpose: Assigns a stable GPU metadata slot to a geometry instance, reusing
 * freed ids first.
 * Parameters: p_instance - instance to register; must be non-null and have
 * gdr_instance_id == UINT32_MAX.
 * Returns: The allocated id.
 * Side effects: Updates owner/alive tables, writes the instance's id and dirty
 * flag, and queues it for metadata upload.
 * Thread safety: Render-thread only.
 * Performance: O(1) fast path; appends to vectors when the id table grows.
 * Limitations: Do not call for an instance that already has an id.
 */
uint32_t RenderForwardClustered::_gdr_alloc_instance_id(GeometryInstanceForwardClustered *p_instance) {
	uint32_t id;
	if (!gdr_instance_free_ids.is_empty()) {
		id = gdr_instance_free_ids[gdr_instance_free_ids.size() - 1];
		gdr_instance_free_ids.resize(gdr_instance_free_ids.size() - 1);
		gdr_instance_owners[id] = p_instance;
		gdr_instance_alive[id] = 1;
	} else {
		id = gdr_instance_owners.size();
		gdr_instance_owners.push_back(p_instance);
		gdr_instance_alive.push_back(1);
	}
	p_instance->gdr_instance_id = id;
	p_instance->gdr_instance_dirty = false;
	_gdr_mark_instance_dirty(p_instance);
	return id;
}

/**
 * Allocates a persistent surface metadata id.
 *
 * Purpose: Assigns a stable GPU metadata slot to a surface cache, reusing freed
 * ids first.
 * Parameters: None.
 * Returns: The allocated id (caller registers owner/alive and marks dirty).
 * Side effects: Appends to the owner/alive tables when the id table grows.
 * Thread safety: Render-thread only.
 * Performance: O(1) fast path.
 * Limitations: Returned id is not yet alive until the caller registers it.
 */
uint32_t RenderForwardClustered::_gdr_alloc_surface_id() {
	uint32_t id;
	if (!gdr_surface_free_ids.is_empty()) {
		id = gdr_surface_free_ids[gdr_surface_free_ids.size() - 1];
		gdr_surface_free_ids.resize(gdr_surface_free_ids.size() - 1);
	} else {
		id = gdr_surface_owners.size();
		gdr_surface_owners.push_back(nullptr);
		gdr_surface_alive.push_back(0);
	}
	return id;
}

/**
 * Releases an instance metadata id for reuse.
 *
 * Purpose: Recycles GPU metadata slots when a geometry instance is freed.
 * Parameters: p_id - id to release; UINT32_MAX or out-of-range is ignored.
 * Returns: Nothing.
 * Side effects: Clears owner/alive state and pushes the id onto the free list.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Stale dirty-list entries are skipped by the alive check during
 * upload collection.
 */
void RenderForwardClustered::_gdr_free_instance_id(uint32_t p_id) {
	if (p_id == UINT32_MAX || p_id >= gdr_instance_alive.size()) {
		return;
	}
	gdr_instance_owners[p_id] = nullptr;
	gdr_instance_alive[p_id] = 0;
	gdr_instance_free_ids.push_back(p_id);
	gdr_render_state_generation++;
}

/**
 * Releases a surface metadata id for reuse.
 *
 * Purpose: Recycles GPU metadata slots when a surface cache is freed.
 * Parameters: p_id - id to release; UINT32_MAX or out-of-range is ignored.
 * Returns: Nothing.
 * Side effects: Clears owner/alive state and pushes the id onto the free list.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Stale dirty-list entries are skipped by the alive check during
 * upload collection.
 */
void RenderForwardClustered::_gdr_free_surface_id(uint32_t p_id) {
	if (p_id == UINT32_MAX || p_id >= gdr_surface_alive.size()) {
		return;
	}
	gdr_surface_owners[p_id] = nullptr;
	gdr_surface_alive[p_id] = 0;
	gdr_surface_free_ids.push_back(p_id);
	gdr_render_state_generation++;
}

/**
 * Marks an instance as needing a metadata upload.
 *
 * Purpose: Deduplicates dirty tracking so each changed instance is uploaded at
 * most once per frame.
 * Parameters: p_instance - instance to mark; null or unregistered instances
 * are ignored.
 * Returns: Nothing.
 * Side effects: Sets gdr_instance_dirty and appends its id when not already
 * dirty (spinlock-protected so parallel dirty-update workers can call it).
 * Thread safety: Thread-safe for distinct instances; the shared dirty id list
 * is protected by gdr_dirty_instance_lock.
 * Performance: O(1) branch plus one uncontended spinlock on first mark.
 * Limitations: No-op until the instance has a GDR id.
 */
void RenderForwardClustered::_gdr_mark_instance_dirty(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr || p_instance->gdr_instance_id == UINT32_MAX) {
		return;
	}
	gdr_dirty_instance_lock.lock();
	if (!p_instance->gdr_instance_dirty) {
		p_instance->gdr_instance_dirty = true;
		gdr_dirty_instance_ids.push_back(p_instance->gdr_instance_id);
	}
	gdr_dirty_instance_lock.unlock();
}

/**
 * Marks a surface as needing a metadata upload.
 *
 * Purpose: Deduplicates dirty tracking for surface metadata.
 * Parameters: p_surface - surface cache to mark; null or unregistered surfaces
 * are ignored.
 * Returns: Nothing.
 * Side effects: Sets gdr_surface_dirty and appends its id when not already
 * dirty.
 * Thread safety: Render-thread only.
 * Performance: O(1) branch.
 * Limitations: No-op until the surface has a GDR id.
 */
void RenderForwardClustered::_gdr_mark_surface_dirty(GeometryInstanceSurfaceDataCache *p_surface) {
	if (p_surface == nullptr || p_surface->gdr_surface_id == UINT32_MAX) {
		return;
	}
	if (!p_surface->gdr_surface_dirty) {
		p_surface->gdr_surface_dirty = true;
		gdr_dirty_surface_ids.push_back(p_surface->gdr_surface_id);
	}
}

/**
 * Returns the surface's GDR id, allocating and registering one on first use.
 *
 * Purpose: Ensures every element's surface has a metadata slot before building
 * descriptors.
 * Parameters: p_surface - surface cache to ensure; must be non-null.
 * Returns: Existing or newly allocated surface id.
 * Side effects: May allocate an id, register owner/alive state and queue the
 * surface as dirty.
 * Thread safety: Render-thread only.
 * Performance: O(1) branch on the fast path.
 * Limitations: None.
 */
uint32_t RenderForwardClustered::_gdr_ensure_surface_id(GeometryInstanceSurfaceDataCache *p_surface) {
	if (p_surface->gdr_surface_id != UINT32_MAX) {
		return p_surface->gdr_surface_id;
	}
	const uint32_t id = _gdr_alloc_surface_id();
	p_surface->gdr_surface_id = id;
	p_surface->gdr_surface_dirty = false;
	gdr_surface_owners[id] = p_surface;
	gdr_surface_alive[id] = 1;
	gdr_layout_generation++;
	_gdr_mark_surface_dirty(p_surface);
	return id;
}

/**
 * Ensures all GPU prep buffers are large enough for the requested counts.
 *
 * Purpose: Grows persistent metadata/descriptor/dirty storage buffers as needed
 * and invalidates dependent uniform sets; newly allocated metadata buffers are
 * repopulated by marking all live entries dirty.
 * Parameters: p_instances - required instance meta slots; p_surfaces - required
 * surface meta slots; p_elements - required element descriptors;
 * p_dirty_instances - required dirty-instance entries; p_dirty_surfaces -
 * required dirty-surface entries.
 * Returns: Nothing.
 * Side effects: May free/recreate storage buffers, invalidate per-list uniform
 * sets, bump gdr_prep_buffer_generation and mark live metadata dirty.
 * Thread safety: Render-thread only.
 * Performance: Early-out when capacities suffice; grows powers of two.
 * Limitations: Must be called before collecting dirty uploads so reallocation
 * marking is included.
 */
void RenderForwardClustered::_gdr_ensure_prep_buffers(uint32_t p_instances, uint32_t p_surfaces, uint32_t p_elements, uint32_t p_dirty_instances, uint32_t p_dirty_surfaces, uint32_t p_dirty_bounds) {
	auto grow_cap = [](uint32_t p_required, uint32_t p_current) {
		uint32_t n = p_current ? p_current : 256u;
		while (n < p_required) {
			n *= 2u;
		}
		return n;
	};
	const uint32_t new_instance_cap = grow_cap(p_instances, gdr_instance_meta_capacity);
	const uint32_t new_surface_cap = grow_cap(p_surfaces, gdr_surface_meta_capacity);
	const uint32_t new_desc_cap = grow_cap(p_elements, gdr_element_desc_capacity);
	const uint32_t new_dirty_instance_cap = grow_cap(p_dirty_instances, gdr_dirty_instance_capacity);
	const uint32_t new_dirty_surface_cap = grow_cap(p_dirty_surfaces, gdr_dirty_surface_capacity);
	const uint32_t new_dirty_bounds_cap = grow_cap(p_dirty_bounds, gdr_dirty_bounds_capacity);
	const bool changed = new_instance_cap != gdr_instance_meta_capacity ||
			new_surface_cap != gdr_surface_meta_capacity ||
			new_desc_cap != gdr_element_desc_capacity ||
			new_dirty_instance_cap != gdr_dirty_instance_capacity ||
			new_dirty_surface_cap != gdr_dirty_surface_capacity ||
			new_dirty_bounds_cap != gdr_dirty_bounds_capacity;
	if (!changed) {
		return;
	}

	// Uniform sets reference the old buffer RIDs; invalidate them before free.
	for (int i = 0; i < RENDER_LIST_MAX; i++) {
		_gdr_free_prep_uniform_set(gdr_prep_uniform_sets[i]);
		gdr_prep_uniform_set_outputs[i] = RID();
		gdr_prep_uniform_set_generations[i] = 0;
	}

	if (new_instance_cap != gdr_instance_meta_capacity) {
		if (gdr_instance_meta_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_instance_meta_buffer);
		}
		if (gdr_instance_aabb_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_instance_aabb_buffer);
		}
		if (gdr_instance_attachment_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_instance_attachment_buffer);
		}
		if (gdr_anim_aabb_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_anim_aabb_uniform_set)) {
			RD::get_singleton()->free_rid(gdr_anim_aabb_uniform_set);
		}
		gdr_anim_aabb_uniform_set = RID();
		if (gdr_anim_aabb_shadow_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_anim_aabb_shadow_buffer);
		}
		gdr_instance_meta_buffer = RD::get_singleton()->storage_buffer_create(new_instance_cap * sizeof(GdrInstanceMeta));
		gdr_instance_aabb_buffer = RD::get_singleton()->storage_buffer_create(new_instance_cap * sizeof(GdrAabbInstanceInfo));
		gdr_instance_attachment_buffer = RD::get_singleton()->storage_buffer_create(new_instance_cap * sizeof(GdrAttachmentInfo));
		// 6 floats per instance: world AABB min (xyz) then max (xyz).
		gdr_anim_aabb_shadow_buffer = RD::get_singleton()->storage_buffer_create(new_instance_cap * 6u * sizeof(float));
		gdr_instance_meta_capacity = new_instance_cap;
		gdr_instance_aabb_capacity = new_instance_cap;
		gdr_anim_aabb_shadow_capacity = new_instance_cap;
		// New buffer is uninitialized: queue every live instance for upload.
		for (uint32_t i = 0; i < gdr_instance_alive.size(); i++) {
			if (gdr_instance_alive[i] && gdr_instance_owners[i] != nullptr) {
				_gdr_mark_instance_dirty(gdr_instance_owners[i]);
			}
		}
	}
	if (new_surface_cap != gdr_surface_meta_capacity) {
		if (gdr_surface_meta_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_surface_meta_buffer);
		}
		if (gdr_lod_profile_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_lod_profile_buffer);
		}
		gdr_surface_meta_buffer = RD::get_singleton()->storage_buffer_create(new_surface_cap * sizeof(GdrSurfaceMeta));
		gdr_lod_profile_buffer = RD::get_singleton()->storage_buffer_create(new_surface_cap * sizeof(GdrLodProfile));
		gdr_surface_meta_capacity = new_surface_cap;
		// New buffers are uninitialized: queue every live surface for upload
		// (surface metadata and its static GPU LOD profile are uploaded together).
		for (uint32_t i = 0; i < gdr_surface_alive.size(); i++) {
			if (gdr_surface_alive[i] && gdr_surface_owners[i] != nullptr) {
				_gdr_mark_surface_dirty(gdr_surface_owners[i]);
			}
		}
	}
	if (new_desc_cap != gdr_element_desc_capacity) {
		for (int i = 0; i < RENDER_LIST_MAX; i++) {
			if (gdr_element_desc_buffers[i].is_valid()) {
				RD::get_singleton()->free_rid(gdr_element_desc_buffers[i]);
			}
			gdr_element_desc_buffers[i] = RD::get_singleton()->storage_buffer_create(new_desc_cap * sizeof(GdrElementDesc));
			// New buffers are uninitialized: force the next descriptor upload.
			gdr_element_desc_gpu_valid[i] = false;
		}
		gdr_element_desc_capacity = new_desc_cap;
	}
	if (new_dirty_instance_cap != gdr_dirty_instance_capacity) {
		if (gdr_dirty_instance_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_dirty_instance_buffer);
		}
		gdr_dirty_instance_buffer = RD::get_singleton()->storage_buffer_create(new_dirty_instance_cap * sizeof(GdrDirtyInstance));
		gdr_dirty_instance_capacity = new_dirty_instance_cap;
	}
	if (new_dirty_surface_cap != gdr_dirty_surface_capacity) {
		if (gdr_dirty_surface_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_dirty_surface_buffer);
		}
		gdr_dirty_surface_buffer = RD::get_singleton()->storage_buffer_create(new_dirty_surface_cap * sizeof(GdrDirtySurface));
		gdr_dirty_surface_capacity = new_dirty_surface_cap;
	}
	if (new_dirty_bounds_cap != gdr_dirty_bounds_capacity) {
		if (gdr_dirty_bounds_buffer.is_valid()) {
			RD::get_singleton()->free_rid(gdr_dirty_bounds_buffer);
		}
		gdr_dirty_bounds_buffer = RD::get_singleton()->storage_buffer_create(new_dirty_bounds_cap * sizeof(GdrDirtyBounds));
		gdr_dirty_bounds_capacity = new_dirty_bounds_cap;
	}
	gdr_prep_buffer_generation++;
}

/**
 * Frees a cached prep uniform set if it is still valid.
 *
 * Purpose: Safely releases cached uniform sets whose RID may already have been
 * freed automatically as a dependency of a freed storage buffer.
 * Parameters: r_uniform_set - uniform set RID to release and clear.
 * Returns: Nothing.
 * Side effects: Calls RenderingDevice::free_rid when the set is still owned
 * and always clears the RID to null.
 * Thread safety: Render-thread only.
 * Performance: O(1) ownership check.
 * Limitations: Only for uniform sets created by _gdr_get_prep_uniform_set().
 */
void RenderForwardClustered::_gdr_free_prep_uniform_set(RID &r_uniform_set) {
	if (r_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(r_uniform_set)) {
		RD::get_singleton()->free_rid(r_uniform_set);
	}
	r_uniform_set = RID();
}

/**
 * Returns a uniform set binding the prep buffers and output instance buffer.
 *
 * Purpose: Caches one compute uniform set per render list, rebuilding it when
 * the output buffer or any prep buffer generation changes.
 * Parameters: p_render_list - render list selecting the cache slot;
 * p_output_buffer - current dynamic instance buffer RID for that list.
 * Returns: A valid uniform set RID (or invalid if creation failed).
 * Side effects: May free and recreate the cached uniform set.
 * Thread safety: Render-thread only.
 * Performance: O(1) on cache hit; one uniform_set_create on change.
 * Limitations: Requires all prep buffers to exist.
 */
RID RenderForwardClustered::_gdr_get_prep_uniform_set(RenderListType p_render_list, RID p_output_buffer) {
	if (gdr_prep_uniform_sets[p_render_list].is_valid() &&
			gdr_prep_uniform_set_outputs[p_render_list] == p_output_buffer &&
			gdr_prep_uniform_set_generations[p_render_list] == gdr_prep_buffer_generation) {
		return gdr_prep_uniform_sets[p_render_list];
	}
	_gdr_free_prep_uniform_set(gdr_prep_uniform_sets[p_render_list]);

	Vector<RD::Uniform> uniforms;
	auto add_uniform = [&](uint32_t p_binding, RD::UniformType p_type, RID p_rid) {
		RD::Uniform u;
		u.binding = p_binding;
		u.uniform_type = p_type;
		u.append_id(p_rid);
		uniforms.push_back(u);
	};
	add_uniform(0, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_instance_meta_buffer);
	add_uniform(1, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_surface_meta_buffer);
	add_uniform(2, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_element_desc_buffers[p_render_list]);
	add_uniform(3, RD::UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC, p_output_buffer);
	add_uniform(4, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_dirty_instance_buffer);
	add_uniform(5, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_dirty_surface_buffer);
	add_uniform(6, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_dirty_bounds_buffer);
	add_uniform(7, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_lod_profile_buffer);
	add_uniform(8, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_instance_aabb_buffer);
	add_uniform(9, RD::UNIFORM_TYPE_STORAGE_BUFFER, gdr_instance_attachment_buffer);

	const RID shader = gdr_prep_shader.version_get_shader(gdr_prep_shader_version, 0);
	gdr_prep_uniform_sets[p_render_list] = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);
	gdr_prep_uniform_set_outputs[p_render_list] = p_output_buffer;
	gdr_prep_uniform_set_generations[p_render_list] = gdr_prep_buffer_generation;
	return gdr_prep_uniform_sets[p_render_list];
}

/**
 * See render_forward_clustered.h: reuses a cached GPU-LOD layout when unchanged.
 *
 * Purpose: Skips the per-element descriptor/repeat/signature build on stable
 * animated layouts where GPU LOD already owns index-range selection, while
 * still refreshing the per-frame render-info draw-group count.
 * Parameters: p_render_list - render-list slot; p_offset - descriptor fill
 * offset (must be 0); p_element_total - element count; p_render_info - optional
 * render info counters.
 * Returns: true when the cached layout was reused.
 * Side effects: Updates signature-frame/valid/stable flags, scene-active state
 * for opaque and gdr_descriptor_build_reused.
 * Thread safety: Render-thread only.
 * Performance: One memcmp over the element pointer array plus scalar checks.
 * Limitations: Only for full-range GPU-LOD lists whose generation counters and
 * element order are unchanged.
 */
bool RenderForwardClustered::_gdr_try_reuse_gpu_lod_layout(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total, int *p_render_info) {
	if (p_offset != 0u || p_element_total == 0u) {
		return false;
	}
	// Attribute opaque-list reuse failures so camera-motion fallbacks can be
	// traced to a specific cache or signature input without changing behaviour.
	auto record_reuse = [&](uint8_t p_reason) {
		if (p_render_list == RENDER_LIST_OPAQUE) {
			GDR::record_gpu_lod_reuse_outcome(p_reason);
		}
	};
	if (!gdr_render_list_gpu_lod_active[p_render_list]) {
		record_reuse(1);
		return false;
	}
	if (!gdr_layout_cache_valid[p_render_list]) {
		record_reuse(2);
		return false;
	}
	if (!_gdr_gpu_lod_ready() || !_gdr_use_gpu_culling(p_element_total)) {
		record_reuse(3);
		return false;
	}
	if (gdr_layout_generation != gdr_layout_generation_cached[p_render_list]) {
		record_reuse(4);
		return false;
	}
	if (gdr_render_state_generation != gdr_layout_state_generation_cached[p_render_list]) {
		record_reuse(5);
		return false;
	}
	RenderList *rl = &render_list[p_render_list];
	const LocalVector<GeometryInstanceSurfaceDataCache *> &shadow = gdr_layout_elements_shadow[p_render_list];
	if (rl->elements.size() != p_element_total || shadow.size() != p_element_total) {
		record_reuse(6);
		return false;
	}
	if (memcmp(rl->elements.ptr(), shadow.ptr(), p_element_total * sizeof(GeometryInstanceSurfaceDataCache *)) != 0) {
		record_reuse(7);
		return false;
	}
	const uint64_t signature_frame = RSG::rasterizer->get_frame_number();
	gdr_render_list_signature_frame[p_render_list] = signature_frame;
	gdr_render_list_signature_valid[p_render_list] = true;
	gdr_render_list_signature_stable[p_render_list] = true;
	if (p_render_list == RENDER_LIST_OPAQUE) {
		gdr_gpu_culling_scene_active = true;
		GDR::record_gpu_lod_signature_outcome(0);
	}
	if (p_render_info) {
		p_render_info[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME] += gdr_layout_draw_calls[p_render_list];
	}
	gdr_descriptor_build_reused = true;
	record_reuse(0);
	return true;
}

/**
 * Builds per-element descriptors and repeat counts for a render-list range.
 *
 * Purpose: Scans the element range, assigns GDR ids, fills the descriptor
 * upload array and computes identical element_info/repeat grouping to the CPU
 * path.
 * Parameters: p_render_list - render list being prepared; p_offset - first
 * element offset; p_element_total - number of elements in this fill;
 * p_render_info - optional render-info counters to update.
 * Returns: Nothing.
 * Side effects: Allocates ids, appends dirty ids, writes element_info and
 * gdr_element_desc_upload.
 * Thread safety: Render-thread only.
 * Performance: Hot path; two-step prefetch pipeline over sorted elements.
 * Limitations: Caller must have resized rl->element_info and
 * gdr_element_desc_upload to cover p_offset + p_element_total.
 */
void RenderForwardClustered::_gdr_build_element_descriptors(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total, int *p_render_info) {
	if (_gdr_try_reuse_gpu_lod_layout(p_render_list, p_offset, p_element_total, p_render_info)) {
		return;
	}
	RenderList *rl = &render_list[p_render_list];
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	GeometryInstanceSurfaceDataCache **elements = rl->elements.ptr();
	RenderElementInfo *element_infos = rl->element_info.ptr();
	GdrElementDesc *descriptors = gdr_element_desc_upload.ptr();
	uint32_t repeats = 0;
	uint32_t draw_groups = 0;
	GeometryInstanceSurfaceDataCache *prev_surface = nullptr;
	const uint64_t signature_frame = RSG::rasterizer->get_frame_number();
	const bool gpu_lod_ready = _gdr_gpu_lod_ready();
	const bool gpu_lod_candidate = gpu_lod_ready && _gdr_use_gpu_culling(p_element_total) && p_render_list != RENDER_LIST_SECONDARY && p_offset == 0u && p_element_total > 0u;
	const bool build_signature = p_offset == 0u && p_render_list != RENDER_LIST_SECONDARY && _gdr_culling_stage_ready() &&
			(signature_frame >= gdr_signature_backoff_until_frame || gpu_lod_candidate);
	uint64_t signature = 1469598103934665603ULL ^ gdr_render_state_generation;
	// GPU LOD folds the LOD/depth-layer bits out of the layout signature so
	// animated LOD/depth churn does not invalidate the cached command stream.
	// The same hash is recomputed without masking if an element turns out to
	// be unsafe for GPU LOD (rare fallback path).
	auto fold_layout_hash = [&](uint64_t p_sig, uint32_t p_i, bool p_mask_lod) {
		const GeometryInstanceSurfaceDataCache *s = elements[p_i + p_offset];
		const GdrElementDesc &d = descriptors[p_i + p_offset];
		const RenderElementInfo &ei = element_infos[p_i + p_offset];
		const uint64_t key1 = p_mask_lod ? (s->sort.sort_key1 & ~uint64_t(0xF0FFu)) : s->sort.sort_key1;
		const uint32_t value = p_mask_lod ? (ei.value & ~0xFFu) : ei.value;
		p_sig = (p_sig ^ uint64_t(reinterpret_cast<uintptr_t>(s))) * 1099511628211ULL;
		p_sig = (p_sig ^ key1) * 1099511628211ULL;
		p_sig = (p_sig ^ s->sort.sort_key2) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->flags)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->color_pass_inclusion_mask)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->uses_lightmap_specular ? 1u : 0u)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->gdr_desc_flags)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->gdr_desc_gi_offset)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t((s->gdr_desc_mirror ? 1u : 0u) | (s->gdr_desc_cant_repeat ? 2u : 0u))) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(d.instance_id)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(d.surface_id)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(s->owner != nullptr ? uint32_t(s->owner->instance_count) : 0u)) * 1099511628211ULL;
		p_sig = (p_sig ^ uint64_t(value)) * 1099511628211ULL;
		return p_sig;
	};
	bool lod_ok = gpu_lod_candidate;
	// When the previous frame used the persistent GPU-culled stream, this
	// frame is expected to reuse it; skip bin construction so stable layouts
	// pay no extra descriptor-build cost. Animated layouts (unstable or in
	// backoff) build the bins for the depth/color pass fast path.
	const bool skip_bins_for_stable_cull = p_render_list == RENDER_LIST_OPAQUE && p_offset == 0u &&
			gdr_render_list_signature_stable[RENDER_LIST_OPAQUE] && _gdr_use_gpu_culling(p_element_total);
	const bool build_bins = p_render_list == RENDER_LIST_OPAQUE && p_offset == 0u && _gdr_command_bins_ready() && !skip_bins_for_stable_cull;
	if (p_render_list == RENDER_LIST_OPAQUE && p_offset != 0u) {
		_gdr_reset_opaque_bins();
	} else if (build_bins) {
		_gdr_prepare_opaque_bins(p_element_total);
	}

	if (p_element_total > 0) {
		GODDEM_PREFETCH_T0(elements[p_offset]);
	}
	if (p_element_total > 1) {
		GODDEM_PREFETCH_T0(elements[p_offset + 1]);
	}

	for (uint32_t i = 0; i < p_element_total; i++) {
		if (i + 2 < p_element_total) {
			GODDEM_PREFETCH_T0(elements[i + p_offset + 2]);
		}
		if (build_bins && i + 4 < p_element_total) {
			// Bin construction reads the compact bin templates, the
			// material/shader fields and the shadow material fields; fetch
			// those lines four elements ahead to hide the cache misses.
			GeometryInstanceSurfaceDataCache *prefetch_surface = elements[i + p_offset + 4];
			GODDEM_PREFETCH_T0(&prefetch_surface->gdr_bin_template[0]);
			GODDEM_PREFETCH_T0(&prefetch_surface->gdr_bin_template[1]);
			GODDEM_PREFETCH_T0(&prefetch_surface->shader);
			GODDEM_PREFETCH_T0(&prefetch_surface->shader_shadow);
		}
		GeometryInstanceSurfaceDataCache *surface = elements[i + p_offset];
		const uint32_t out_index = p_offset + i;

		// 1. Assign persistent metadata ids on first use and fill the descriptor.
		// The cached surface fields avoid touching the owner on the hot path.
		uint32_t instance_id = surface->gdr_desc_instance_id;
		if (unlikely(instance_id == UINT32_MAX)) {
			GeometryInstanceForwardClustered *inst = surface->owner;
			instance_id = inst->gdr_instance_id;
			if (instance_id == UINT32_MAX) {
				instance_id = _gdr_alloc_instance_id(inst);
			}
			surface->gdr_desc_instance_id = instance_id;
		}
		uint32_t surface_id = surface->gdr_surface_id;
		if (unlikely(surface_id == UINT32_MAX)) {
			surface_id = _gdr_ensure_surface_id(surface);
		}
		GdrElementDesc &desc = descriptors[out_index];
		desc.instance_id = instance_id;
		desc.surface_id = surface_id;
		desc.flags = surface->gdr_desc_flags;
		desc.gi_offset = surface->gdr_desc_gi_offset;

		// 2. Group consecutive identical elements into repeat counts.
		// GPU LOD lists cannot share one GPU-selected LOD across repeated
		// instances of a LOD-bearing surface, so those elements stay single.
		// LOD-less surfaces group on the LOD/depth-masked key so grouping and
		// element order remain stable while animated bounds change.
		const bool cant_repeat = surface->gdr_desc_cant_repeat;
		const bool gpu_lod_lod_surface = gpu_lod_candidate && mesh_storage->mesh_surface_has_lod(surface->surface);
		const uint64_t repeat_key1 = gpu_lod_candidate ? (surface->sort.sort_key1 & ~uint64_t(0xF0FFu)) : surface->sort.sort_key1;
		const uint64_t prev_key1 = (prev_surface != nullptr && gpu_lod_candidate) ? (prev_surface->sort.sort_key1 & ~uint64_t(0xF0FFu)) : (prev_surface != nullptr ? prev_surface->sort.sort_key1 : 0);
		const bool same_as_prev = prev_surface != nullptr && !cant_repeat && !gpu_lod_lod_surface &&
				prev_key1 == repeat_key1 &&
				prev_surface->sort.sort_key2 == surface->sort.sort_key2 &&
				prev_surface->uses_lightmap_specular == surface->uses_lightmap_specular &&
				surface->gdr_desc_mirror == prev_surface->gdr_desc_mirror &&
				repeats < RenderElementInfo::MAX_REPEATS;
		if (same_as_prev) {
			repeats++;
		} else {
			if (repeats > 0) {
				for (uint32_t j = 1; j <= repeats; j++) {
					element_infos[out_index - j].repeat = j;
				}
			}
			repeats = 1;
			draw_groups++;
		}
		if (lod_ok && !_gdr_gpu_lod_element_safe(surface)) {
			lod_ok = false;
			if (!gdr_gpu_lod_reject_announced[p_render_list] && GDR::is_debug_validation_enabled()) {
				gdr_gpu_lod_reject_announced[p_render_list] = true;
				print_line("GDR: GPU LOD reject list=" + itos(int(p_render_list)) + " reason=safe has_lod=" + (mesh_storage->mesh_surface_has_lod(surface->surface) ? "1" : "0") + " has_gpu_lod=" + (mesh_storage->mesh_surface_has_gpu_lod(surface->surface) ? "1" : "0") + " single=" + (surface->gdr_desc_instance_single ? "1" : "0") + " flags=" + itos(surface->owner ? int(surface->owner->base_flags) : 0) + " meshi=" + ((surface->owner && surface->owner->mesh_instance.is_valid()) ? "1" : "0") + " icount=" + itos(surface->owner ? int(surface->owner->instance_count) : 0));
			}
		}

		RenderElementInfo &element_info = element_infos[out_index];
		element_info.value = uint32_t(surface->sort.sort_key1 & 0xFFF) | (uint32_t(surface->uses_lightmap_specular) << 12);
		if (build_bins) {
			_gdr_fill_opaque_bin_entries(surface, element_info, out_index);
		}
		if (build_signature) {
			// Hash the complete per-element draw layout so the persistent
			// render-list command stream can be reused when unchanged.
			signature = fold_layout_hash(signature, i, gpu_lod_candidate);
		}
		prev_surface = (cant_repeat || gpu_lod_lod_surface) ? nullptr : surface;
	}

	if (repeats > 0) {
		for (uint32_t j = 1; j <= repeats; j++) {
			element_infos[p_offset + p_element_total - j].repeat = j;
		}
	}
	if (p_render_info) {
		p_render_info[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME] += draw_groups;
	}

	if (build_signature) {
		const bool gpu_lod_active = gpu_lod_candidate && lod_ok;
		if (gpu_lod_candidate && !gpu_lod_active) {
			// An element needed the exact CPU LOD path: rebuild the untouched
			// full layout signature so LOD/depth changes keep invalidating.
			signature = 1469598103934665603ULL ^ gdr_render_state_generation;
			for (uint32_t i = 0; i < p_element_total; i++) {
				signature = fold_layout_hash(signature, i, false);
			}
		}
		// Fold the GPU LOD mode into the signature so entries built with and
		// without GPU-selected LOD never alias even when all LOD indices are 0.
		signature = (signature ^ (gpu_lod_active ? 0x9E3779B97F4A7C15ULL : 0x243F6A8885A308D3ULL)) * 1099511628211ULL;
		gdr_render_list_gpu_lod_active[p_render_list] = gpu_lod_active;
		if (gpu_lod_active && !gdr_gpu_lod_announced[p_render_list]) {
			gdr_gpu_lod_announced[p_render_list] = true;
			if (GDR::is_debug_validation_enabled()) {
				print_line("GDR: GPU LOD active list=" + itos(int(p_render_list)) + " elements=" + itos(p_element_total));
			}
		}
		gdr_render_list_signature[p_render_list] = signature;
		if (gpu_lod_active) {
			LocalVector<GeometryInstanceSurfaceDataCache *> &shadow = gdr_layout_elements_shadow[p_render_list];
			shadow.resize(p_element_total);
			memcpy(shadow.ptr(), elements + p_offset, p_element_total * sizeof(GeometryInstanceSurfaceDataCache *));
			gdr_layout_generation_cached[p_render_list] = gdr_layout_generation;
			gdr_layout_state_generation_cached[p_render_list] = gdr_render_state_generation;
			gdr_layout_draw_calls[p_render_list] = draw_groups;
			gdr_layout_cache_valid[p_render_list] = true;
		} else {
			gdr_layout_cache_valid[p_render_list] = false;
		}
		gdr_render_list_signature_frame[p_render_list] = signature_frame;
		gdr_render_list_signature_valid[p_render_list] = true;
		const bool generation_stable = gdr_render_list_prev_generation[p_render_list] == gdr_render_state_generation;
		const bool signature_matches = gdr_render_list_prev_signature[p_render_list] == signature;
		const bool stable = generation_stable && signature_matches;
		const bool was_stable = gdr_render_list_signature_stable[p_render_list];
		gdr_render_list_signature_stable[p_render_list] = stable;
		gdr_render_list_prev_generation[p_render_list] = gdr_render_state_generation;
		gdr_render_list_prev_signature[p_render_list] = signature;
		if (p_render_list == RENDER_LIST_OPAQUE) {
			GDR::record_gpu_lod_signature_outcome(generation_stable ? (signature_matches ? 0 : 2) : 1);
			if (stable) {
				gdr_signature_unstable_frames = 0;
			} else if (!gpu_lod_ready) {
				// The adaptive guard only pauses hashing when GPU LOD cannot
				// decouple animated LOD/depth churn from the layout signature.
				gdr_signature_unstable_frames++;
				if (gdr_signature_unstable_frames >= 8u) {
					// Animated scenes change LOD/depth order every frame; pause
					// layout hashing instead of paying it without cache reuse.
					gdr_signature_unstable_frames = 0;
					gdr_signature_backoff_until_frame = signature_frame + 600u;
				}
			}
			gdr_gpu_culling_scene_active = stable;
			if (stable && !was_stable && _gdr_spatial_stage_ready()) {
				// Seed the GPU local-AABB mirror on the first active frame so the
				// spatial pass computes exact world bounds for every instance.
				for (uint32_t i = 0; i < gdr_instance_alive.size(); i++) {
					if (gdr_instance_alive[i] && gdr_instance_owners[i] != nullptr) {
						_gdr_mark_instance_dirty(gdr_instance_owners[i]);
					}
				}
				gdr_spatial_bounds_prev_tracking = true;
			}
		}
	} else {
		gdr_render_list_signature_valid[p_render_list] = false;
		gdr_render_list_signature_stable[p_render_list] = false;
		gdr_render_list_gpu_lod_active[p_render_list] = false;
		gdr_layout_cache_valid[p_render_list] = false;
		if (p_render_list == RENDER_LIST_OPAQUE) {
			GDR::record_gpu_lod_signature_outcome(3);
			gdr_gpu_culling_scene_active = false;
		}
	}
}

/**
 * Returns/rebuilds the GPU AABB profile for one mesh RID.
 *
 * Purpose: Extracts per-surface active-bone AABBs and transforms from
 * MeshStorage once per mesh version, appending them to the GPU profile arrays.
 * Parameters: p_mesh - mesh RID; r_surface_offset/r_surface_count - output
 * profile range.
 * Returns: true when a usable profile exists.
 * Side effects: May append profile/bone entries, bump the profile generation
 * and mark profile tables dirty for upload.
 * Thread safety: Render-thread only.
 * Performance: O(surfaces * active bones) on first build/change; O(1) hit.
 * Limitations: Mirrors mesh_get_aabb() without instance custom AABB overrides.
 */
bool RenderForwardClustered::_gdr_get_mesh_aabb_profile(RID p_mesh, uint32_t &r_surface_offset, uint32_t &r_surface_count) {
	r_surface_offset = 0;
	r_surface_count = 0;
	if (!p_mesh.is_valid()) {
		return false;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage == nullptr) {
		return false;
	}
	const uint64_t version = mesh_storage->mesh_get_gpu_aabb_version(p_mesh);
	GdrMeshAabbProfileCache *cached = gdr_mesh_aabb_cache.getptr(p_mesh);
	if (cached != nullptr && cached->version == version && cached->valid) {
		r_surface_offset = cached->surface_offset;
		r_surface_count = cached->surface_count;
		return true;
	}
	GdrMeshAabbProfileCache entry;
	entry.version = version;
	entry.surface_offset = gdr_aabb_surface_profiles.size();
	const AABB custom_aabb = mesh_storage->mesh_get_custom_aabb(p_mesh);
	if (custom_aabb != AABB()) {
		GdrAabbSurfaceProfile prof;
		memset(&prof, 0, sizeof(prof));
		prof.mode = 1u;
		prof.static_min[0] = custom_aabb.position.x;
		prof.static_min[1] = custom_aabb.position.y;
		prof.static_min[2] = custom_aabb.position.z;
		prof.static_max[0] = custom_aabb.position.x + custom_aabb.size.x;
		prof.static_max[1] = custom_aabb.position.y + custom_aabb.size.y;
		prof.static_max[2] = custom_aabb.position.z + custom_aabb.size.z;
		gdr_aabb_surface_profiles.push_back(prof);
		entry.surface_count = 1;
		entry.valid = true;
	} else {
		const int surface_count = mesh_storage->mesh_get_surface_count(p_mesh);
		for (int s = 0; s < surface_count; s++) {
			int mode = 1;
			Transform3D skeleton_to_mesh;
			AABB static_aabb;
			LocalVector<int> bone_indices;
			LocalVector<AABB> bone_aabbs;
			if (!mesh_storage->mesh_build_gpu_aabb_surface(p_mesh, s, mode, skeleton_to_mesh, static_aabb, bone_indices, bone_aabbs)) {
				continue;
			}
			GdrAabbSurfaceProfile prof;
			memset(&prof, 0, sizeof(prof));
			prof.bone_offset = gdr_aabb_bone_entries.size();
			prof.bone_count = mode == 0 ? bone_indices.size() : 0;
			prof.mode = uint32_t(mode);
			if (mode == 0) {
				RendererRD::MaterialStorage::store_transform_transposed_3x4(skeleton_to_mesh, prof.skeleton_to_mesh);
				for (uint32_t k = 0; k < bone_indices.size(); k++) {
					GdrAabbBoneEntry bone_entry;
					memset(&bone_entry, 0, sizeof(bone_entry));
					bone_entry.bone_index = bone_indices[k];
					const AABB &baabb = bone_aabbs[k];
					bone_entry.aabb_min[0] = baabb.position.x;
					bone_entry.aabb_min[1] = baabb.position.y;
					bone_entry.aabb_min[2] = baabb.position.z;
					bone_entry.aabb_max[0] = baabb.position.x + baabb.size.x;
					bone_entry.aabb_max[1] = baabb.position.y + baabb.size.y;
					bone_entry.aabb_max[2] = baabb.position.z + baabb.size.z;
					gdr_aabb_bone_entries.push_back(bone_entry);
				}
			} else {
				prof.static_min[0] = static_aabb.position.x;
				prof.static_min[1] = static_aabb.position.y;
				prof.static_min[2] = static_aabb.position.z;
				prof.static_max[0] = static_aabb.position.x + static_aabb.size.x;
				prof.static_max[1] = static_aabb.position.y + static_aabb.size.y;
				prof.static_max[2] = static_aabb.position.z + static_aabb.size.z;
			}
			gdr_aabb_surface_profiles.push_back(prof);
		}
		entry.surface_count = gdr_aabb_surface_profiles.size() - entry.surface_offset;
		entry.valid = entry.surface_count > 0;
	}
	if (cached != nullptr) {
		*cached = entry;
	} else {
		gdr_mesh_aabb_cache.insert(p_mesh, entry);
	}
	gdr_aabb_profiles_dirty = true;
	gdr_aabb_profile_generation++;
	r_surface_offset = entry.surface_offset;
	r_surface_count = entry.surface_count;
	return entry.valid;
}

/**
 * Fills the static GPU AABB mapping for one GDR instance.
 *
 * Purpose: Captures skeleton atlas offset, mesh profile range and extra margin
 * so the GPU animation AABB pass can compute exact skinned bounds. Also maps
 * GPU-driven BoneAttachment prop instances (GDR attachment path) onto the same
 * profile table while deriving their transform from the skeleton global mirror.
 * Parameters: p_instance - GDR geometry instance; r_info - output record.
 * Returns: Nothing.
 * Side effects: May build the mesh's GPU AABB profile.
 * Thread safety: Render-thread only.
 * Performance: O(1) plus rare profile build.
 * Limitations: Disabled for non-mesh, non-skinned/non-attachment or custom-AABB
 * instances.
 */
void RenderForwardClustered::_gdr_fill_instance_aabb_info(const GeometryInstanceForwardClustered *p_instance, GdrAabbInstanceInfo &r_info) {
	memset(&r_info, 0, sizeof(r_info));
	if (p_instance == nullptr || p_instance->data == nullptr || p_instance->data->base_type != RSE::INSTANCE_MESH) {
		return;
	}
	if (p_instance->custom_aabb_active || !p_instance->data->base.is_valid()) {
		return;
	}
	const bool attachment = p_instance->gdr_attachment_enabled && p_instance->gdr_attachment_skeleton.is_valid() && p_instance->gdr_attachment_bone >= 0;
	if (!attachment && !p_instance->data->skeleton.is_valid()) {
		return;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage == nullptr) {
		return;
	}
	uint32_t atlas_offset = 0;
	const RID skeleton_rid = attachment ? p_instance->gdr_attachment_skeleton : p_instance->data->skeleton;
	if (!mesh_storage->skeleton_get_atlas_offset(skeleton_rid, atlas_offset)) {
		return;
	}
	uint32_t surface_offset = 0;
	uint32_t surface_count = 0;
	if (!_gdr_get_mesh_aabb_profile(p_instance->data->base, surface_offset, surface_count)) {
		return;
	}
	r_info.atlas_offset = atlas_offset;
	r_info.surface_offset = surface_offset;
	r_info.surface_count = surface_count;
	r_info.flags = attachment ? 2u : 1u;
	r_info.extra_margin = p_instance->extra_margin;
}

/**
 * Uploads GPU AABB profile tables when changed.
 *
 * Purpose: Pushes surface and bone AABB tables to persistent storage buffers
 * bound by the GPU animation AABB compute pass.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: May create/grow buffers and upload arrays; clears the dirty
 * flag.
 * Thread safety: Render-thread only.
 * Performance: Skipped while profiles are unchanged.
 * Limitations: Requires CPU profile arrays populated by
 * _gdr_get_mesh_aabb_profile().
 */
void RenderForwardClustered::_gdr_upload_aabb_profiles() {
	if (!gdr_aabb_profiles_dirty) {
		return;
	}
	auto ensure_buffer = [&](RID &r_buffer, uint32_t &r_capacity, uint32_t p_required, uint32_t p_stride) {
		if (p_required <= r_capacity) {
			return;
		}
		uint32_t new_capacity = r_capacity ? r_capacity : 64u;
		while (new_capacity < p_required) {
			new_capacity *= 2u;
		}
		if (gdr_anim_aabb_uniform_set.is_valid()) {
			if (RD::get_singleton()->uniform_set_is_valid(gdr_anim_aabb_uniform_set)) {
				RD::get_singleton()->free_rid(gdr_anim_aabb_uniform_set);
			}
			gdr_anim_aabb_uniform_set = RID();
		}
		if (r_buffer.is_valid()) {
			RD::get_singleton()->free_rid(r_buffer);
		}
		r_buffer = RD::get_singleton()->storage_buffer_create(new_capacity * p_stride);
		r_capacity = new_capacity;
	};
	ensure_buffer(gdr_aabb_surface_profile_buffer, gdr_aabb_surface_profile_capacity, MAX(uint32_t(1), uint32_t(gdr_aabb_surface_profiles.size())), sizeof(GdrAabbSurfaceProfile));
	ensure_buffer(gdr_aabb_bone_entry_buffer, gdr_aabb_bone_entry_capacity, MAX(uint32_t(1), uint32_t(gdr_aabb_bone_entries.size())), sizeof(GdrAabbBoneEntry));
	if (!gdr_aabb_surface_profiles.is_empty()) {
		RD::get_singleton()->buffer_update(gdr_aabb_surface_profile_buffer, 0, gdr_aabb_surface_profiles.size() * sizeof(GdrAabbSurfaceProfile), gdr_aabb_surface_profiles.ptr());
	}
	if (!gdr_aabb_bone_entries.is_empty()) {
		RD::get_singleton()->buffer_update(gdr_aabb_bone_entry_buffer, 0, gdr_aabb_bone_entries.size() * sizeof(GdrAabbBoneEntry), gdr_aabb_bone_entries.ptr());
	}
	gdr_aabb_profiles_dirty = false;
}

/**
 * Returns the cached GPU animation AABB compute uniform set.
 *
 * Purpose: Binds skeleton atlas/global-pose mirrors, instance metadata,
 * instance AABB/attachment info and profile tables for the animation/attachment
 * AABB compute pass.
 * Parameters: None.
 * Returns: Valid uniform set or invalid when a binding is unavailable.
 * Side effects: May free/recreate the cached set when any bound RID changes.
 * Thread safety: Render-thread only.
 * Performance: O(1) cache hit.
 * Limitations: Requires MeshStorage skeleton atlas and global-pose buffers.
 */
RID RenderForwardClustered::_gdr_get_anim_aabb_uniform_set() {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage == nullptr) {
		return RID();
	}
	const RID atlas_buffer = mesh_storage->get_skeleton_atlas_buffer();
	const RID global_buffer = mesh_storage->get_skeleton_global_buffer();
	if (!atlas_buffer.is_valid() || !global_buffer.is_valid() ||
			!gdr_instance_meta_buffer.is_valid() || !gdr_instance_aabb_buffer.is_valid() ||
			!gdr_instance_attachment_buffer.is_valid() || !gdr_anim_aabb_shadow_buffer.is_valid() ||
			!gdr_aabb_surface_profile_buffer.is_valid() || !gdr_aabb_bone_entry_buffer.is_valid()) {
		return RID();
	}
	if (gdr_anim_aabb_uniform_set.is_valid() &&
			gdr_anim_aabb_uniform_atlas == atlas_buffer &&
			gdr_anim_aabb_uniform_global == global_buffer &&
			gdr_anim_aabb_uniform_meta == gdr_instance_meta_buffer &&
			gdr_anim_aabb_uniform_info == gdr_instance_aabb_buffer &&
			gdr_anim_aabb_uniform_attachment == gdr_instance_attachment_buffer &&
			gdr_anim_aabb_uniform_profiles == gdr_aabb_surface_profile_buffer &&
			gdr_anim_aabb_uniform_entries == gdr_aabb_bone_entry_buffer &&
			gdr_anim_aabb_uniform_shadow == gdr_anim_aabb_shadow_buffer &&
			RD::get_singleton()->uniform_set_is_valid(gdr_anim_aabb_uniform_set)) {
		return gdr_anim_aabb_uniform_set;
	}
	if (gdr_anim_aabb_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_anim_aabb_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_anim_aabb_uniform_set);
	}
	Vector<RD::Uniform> uniforms;
	auto add_uniform = [&](uint32_t p_binding, RID p_rid) {
		RD::Uniform u;
		u.binding = p_binding;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		u.append_id(p_rid);
		uniforms.push_back(u);
	};
	add_uniform(0, atlas_buffer);
	add_uniform(1, gdr_instance_meta_buffer);
	add_uniform(2, gdr_instance_aabb_buffer);
	add_uniform(3, gdr_aabb_surface_profile_buffer);
	add_uniform(4, gdr_aabb_bone_entry_buffer);
	add_uniform(5, gdr_instance_attachment_buffer);
	add_uniform(6, global_buffer);
	add_uniform(7, gdr_anim_aabb_shadow_buffer);
	const RID shader = gdr_anim_aabb_shader.version_get_shader(gdr_anim_aabb_shader_version, 0);
	gdr_anim_aabb_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);
	gdr_anim_aabb_uniform_atlas = atlas_buffer;
	gdr_anim_aabb_uniform_global = global_buffer;
	gdr_anim_aabb_uniform_meta = gdr_instance_meta_buffer;
	gdr_anim_aabb_uniform_info = gdr_instance_aabb_buffer;
	gdr_anim_aabb_uniform_attachment = gdr_instance_attachment_buffer;
	gdr_anim_aabb_uniform_profiles = gdr_aabb_surface_profile_buffer;
	gdr_anim_aabb_uniform_entries = gdr_aabb_bone_entry_buffer;
	gdr_anim_aabb_uniform_shadow = gdr_anim_aabb_shadow_buffer;
	return gdr_anim_aabb_uniform_set;
}

/**
 * Dispatches the GPU animation AABB compute pass.
 *
 * Purpose: Derives local/world AABBs for skinned instances from the skeleton
 * atlas and uploaded mesh profiles, and updates transform/AABB for GPU-driven
 * BoneAttachment props from the skeleton global-pose mirror, writing
 * GdrInstanceMeta so GPU culling/LOD and instance-data expansion consume exact
 * GPU-animated bounds.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Uploads profiles if needed and records one compute dispatch.
 * Thread safety: Render-thread only.
 * Performance: One dispatch over the GDR instance id range when active.
 * Limitations: Requires gpu_animation, spatial processing and active GPU
 * culling on the opaque list.
 */
void RenderForwardClustered::_gdr_dispatch_anim_aabb() {
	if (!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) || !GDR::is_gpu_animation_ready() ||
			!_gdr_spatial_stage_ready() || !gdr_gpu_culling_scene_active) {
		return;
	}
	if (gdr_instance_owners.is_empty() || !gdr_anim_aabb_pipeline.is_valid()) {
		return;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage == nullptr || !mesh_storage->gdr_animation_has_instances()) {
		return;
	}
	_gdr_upload_aabb_profiles();
	const RID uniform_set = _gdr_get_anim_aabb_uniform_set();
	if (!uniform_set.is_valid()) {
		return;
	}
	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_anim_aabb_pipeline);
	RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
	GdrAnimAabbParams params = { uint32_t(gdr_instance_owners.size()), { 0u, 0u, 0u } };
	RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
	RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
	RD::get_singleton()->compute_list_end();
	if (_gdr_should_read_shadow_bounds()) {
		_gdr_readback_shadow_bounds(params.count);
	}
}

/**
 * Decides whether the GPU shadow-bounds mirror must run this frame.
 *
 * Purpose: The mirror is only needed when GPU animation owns skeletons and the
 * CPU shadow caster cull would otherwise use stale bounds, i.e. a shadow pass is
 * present. Keeping it conditional avoids a per-frame readback stall in the
 * common shadow-free path.
 * Parameters: None.
 * Returns: true when a shadow pass exists and GPU animation is ready.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Depends on the current frame's shadow readiness inputs.
 */
bool RenderForwardClustered::_gdr_should_read_shadow_bounds() const {
	if (!GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) || !GDR::is_gpu_animation_ready()) {
		return false;
	}
	if (!gdr_shadow_pass_present) {
		return false;
	}
	return gdr_anim_aabb_shadow_buffer.is_valid() && !gdr_instance_owners.is_empty();
}

/**
 * Mirrors GPU skinned world AABBs back to the CPU for shadow caster culling.
 *
 * Purpose: Reads the AABB pass's world-bounds output and stores each GDR
 * instance's world AABB (and validity) so `_scene_cull` can cull shadow casters
 * with GPU bounds while GPU animation owns the skeletons.
 * Parameters: p_count - Number of dispatched instances to read back.
 * Returns: Nothing.
 * Side effects: Writes owner gdr_shadow_world_min/max/valid.
 * Thread safety: Render-thread only.
 * Performance: One synchronous buffer read of p_count*6 floats; called only
 * when shadows require it.
 * Limitations: One frame behind the producing pass; the AABB shader writes a
 * 1e30 sentinel for slots it did not cover, which clears validity here.
 */
void RenderForwardClustered::_gdr_readback_shadow_bounds(uint32_t p_count) {
	if (!gdr_anim_aabb_shadow_buffer.is_valid() || p_count == 0u || gdr_shadow_bounds_readback == nullptr) {
		return;
	}
	const uint32_t capped = MIN(p_count, gdr_anim_aabb_shadow_capacity);
	if (capped == 0u) {
		return;
	}
	if (gdr_shadow_bounds_read_pending) {
		// At most one deferred read in flight. The mirror already lags the
		// producing pass, so skipping a frame just adds a little more latency and
		// avoids piling up requests or stalling the queue.
		return;
	}
	gdr_shadow_bounds_read_pending = true;
	const uint32_t float_count = capped * 6u;
	Callable callback = callable_mp(gdr_shadow_bounds_readback, &GdrShadowBoundsReadback::_apply).bind(capped);
	Error err = RD::get_singleton()->buffer_get_data_async(gdr_anim_aabb_shadow_buffer, callback, 0u, float_count * (uint32_t)sizeof(float));
	if (err != OK) {
		// Fallback to a synchronous read so shadow caster culling still receives
		// bounds on drivers/platforms without async download support.
		gdr_shadow_bounds_read_pending = false;
		Vector<uint8_t> data = RD::get_singleton()->buffer_get_data(gdr_anim_aabb_shadow_buffer, 0u, float_count * (uint32_t)sizeof(float));
		_gdr_apply_shadow_bounds(data, capped);
	}
}

void RenderForwardClustered::GdrShadowBoundsReadback::set_owner(RenderForwardClustered *p_owner) {
	owner = p_owner;
}

void RenderForwardClustered::GdrShadowBoundsReadback::_apply(const PackedByteArray &p_data, uint32_t p_count) {
	if (owner == nullptr) {
		return;
	}
	owner->_gdr_apply_shadow_bounds(p_data, p_count);
}

void RenderForwardClustered::_gdr_apply_shadow_bounds(const PackedByteArray &p_data, uint32_t p_count) {
	gdr_shadow_bounds_read_pending = false;
	if (!gdr_anim_aabb_shadow_buffer.is_valid() || p_count == 0u) {
		return;
	}
	const uint32_t capped = MIN(p_count, gdr_anim_aabb_shadow_capacity);
	if (capped == 0u) {
		return;
	}
	const uint32_t float_count = capped * 6u;
	if ((uint32_t)p_data.size() < float_count * (uint32_t)sizeof(float)) {
		return;
	}
	const float *src = reinterpret_cast<const float *>(p_data.ptr());
	for (uint32_t id = 0u; id < capped; id++) {
		if (id >= gdr_instance_alive.size() || !gdr_instance_alive[id]) {
			continue;
		}
		GeometryInstanceForwardClustered *inst = gdr_instance_owners[id];
		if (inst == nullptr) {
			continue;
		}
		const float *b = src + id * 6u;
		if (b[0] >= 1.0e29f) {
			inst->gdr_shadow_world_valid = false;
			continue;
		}
		inst->gdr_shadow_world_min[0] = b[0];
		inst->gdr_shadow_world_min[1] = b[1];
		inst->gdr_shadow_world_min[2] = b[2];
		inst->gdr_shadow_world_max[0] = b[3];
		inst->gdr_shadow_world_max[1] = b[4];
		inst->gdr_shadow_world_max[2] = b[5];
		inst->gdr_shadow_world_valid = true;
	}
}

void RenderForwardClustered::_gdr_collect_dirty_instances() {
	gdr_dirty_instance_upload.clear();
	const bool spatial = _gdr_spatial_stage_ready();
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	if (mesh_storage != nullptr) {
		const uint64_t layout_generation = mesh_storage->get_skeleton_atlas_layout_generation();
		if (layout_generation != gdr_aabb_skeleton_layout_generation_seen) {
			gdr_aabb_skeleton_layout_generation_seen = layout_generation;
			for (uint32_t i = 0; i < gdr_instance_alive.size(); i++) {
				if (gdr_instance_alive[i] && gdr_instance_owners[i] != nullptr) {
					_gdr_mark_instance_dirty(gdr_instance_owners[i]);
				}
			}
		}
	}
	if (gdr_aabb_profile_generation != gdr_aabb_profile_generation_seen) {
		gdr_aabb_profile_generation_seen = gdr_aabb_profile_generation;
		for (uint32_t i = 0; i < gdr_instance_alive.size(); i++) {
			if (gdr_instance_alive[i] && gdr_instance_owners[i] != nullptr) {
				_gdr_mark_instance_dirty(gdr_instance_owners[i]);
			}
		}
	}
	for (uint32_t id : gdr_dirty_instance_ids) {
		if (id >= gdr_instance_alive.size() || !gdr_instance_alive[id]) {
			continue;
		}
		GeometryInstanceForwardClustered *inst = gdr_instance_owners[id];
		if (inst == nullptr) {
			continue;
		}
		inst->gdr_instance_dirty = false;
		GdrDirtyInstance entry;
		entry.id = id;
		GdrInstanceMeta &m = entry.meta;
		RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->transform, m.transform);
		RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->prev_transform, m.prev_transform);
		m.layer_mask = inst->layer_mask;
		m.instance_uniforms_ofs = uint32_t(inst->shader_uniforms_offset);
		const Rect2 &lm = inst->lightmap_uv_scale;
		m.lightmap_uv_scale[0] = lm.position.x;
		m.lightmap_uv_scale[1] = lm.position.y;
		m.lightmap_uv_scale[2] = lm.size.x;
		m.lightmap_uv_scale[3] = lm.size.y;
		m.store_transform_cache = inst->store_transform_cache ? 1u : 0u;
		entry.attachment = GdrAttachmentInfo();
		if (inst->gdr_attachment_enabled && inst->gdr_attachment_skeleton.is_valid() && inst->gdr_attachment_bone >= 0) {
			uint32_t attachment_atlas_offset = 0;
			if (mesh_storage != nullptr && mesh_storage->skeleton_get_atlas_offset(inst->gdr_attachment_skeleton, attachment_atlas_offset)) {
				entry.attachment.flags = 1u;
				entry.attachment.bone_index = inst->gdr_attachment_bone;
				entry.attachment.atlas_offset = attachment_atlas_offset;
				RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->gdr_attachment_skeleton_world, entry.attachment.skeleton_world);
				RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->gdr_attachment_mesh_local, entry.attachment.mesh_local);
				entry.attachment.lod_bias = inst->lod_bias;
			}
		}
		// With GPU spatial processing active the metadata carries the local
		// AABB; the spatial compute pass derives the world AABB on the GPU.
		const AABB &aabb = spatial ? inst->aabb : inst->transformed_aabb;
		m.aabb_min[0] = aabb.position.x;
		m.aabb_min[1] = aabb.position.y;
		m.aabb_min[2] = aabb.position.z;
		m.aabb_min[3] = 0.0f;
		m.aabb_max[0] = aabb.position.x + aabb.size.x;
		m.aabb_max[1] = aabb.position.y + aabb.size.y;
		m.aabb_max[2] = aabb.position.z + aabb.size.z;
		m.aabb_max[3] = 0.0f;
		m.world_aabb_min[0] = 0.0f;
		m.world_aabb_min[1] = 0.0f;
		m.world_aabb_min[2] = 0.0f;
		m.world_aabb_min[3] = 0.0f;
		m.world_aabb_max[0] = 0.0f;
		m.world_aabb_max[1] = 0.0f;
		m.world_aabb_max[2] = 0.0f;
		m.world_aabb_max[3] = 0.0f;
		m.cull_flags = inst->ignore_all_culling ? 1u : 0u;
		m.lod_model_scale = inst->lod_model_scale * inst->lod_bias;
		// The per-instance GPU AABB mapping (atlas offset + surface profile
		// range) depends only on the skeleton atlas layout, the mesh profile
		// generation, the attachment mapping and the extra margin. Cache it so a
		// pure transform change (moving root) does not repeat the mesh/skeleton
		// lookups for every part every frame.
		uint32_t aabb_margin_bits = 0;
		memcpy(&aabb_margin_bits, &inst->extra_margin, sizeof(aabb_margin_bits));
		const uint64_t aabb_key =
				uint64_t(gdr_aabb_profile_generation) * 0x9E3779B97F4A7C15ULL ^
				(mesh_storage != nullptr ? mesh_storage->get_skeleton_atlas_layout_generation() : 0ULL) * 0xC2B2AE3D27D4EB4FULL ^
				(uint64_t(inst->gdr_attachment_enabled ? 1u : 0u) << 5) ^
				(uint64_t(uint32_t(inst->gdr_attachment_bone)) << 6) ^
				(uint64_t(inst->gdr_attachment_skeleton.is_valid() ? 1u : 0u) << 46) ^
				(uint64_t(inst->custom_aabb_active ? 1u : 0u) << 47) ^
				(uint64_t(inst->data->skeleton.is_valid() ? 1u : 0u) << 48) ^
				inst->data->base.get_id() ^
				(inst->data->skeleton.is_valid() ? inst->data->skeleton.get_id() : 0ULL) ^
				(uint64_t(aabb_margin_bits) * 0x2545F4914F6CDD1DULL);
		if (inst->gdr_cached_aabb_valid && inst->gdr_cached_aabb_key == aabb_key) {
			entry.aabb.atlas_offset = inst->gdr_cached_aabb_atlas_offset;
			entry.aabb.surface_offset = inst->gdr_cached_aabb_surface_offset;
			entry.aabb.surface_count = inst->gdr_cached_aabb_surface_count;
			entry.aabb.flags = inst->gdr_cached_aabb_flags;
			entry.aabb.extra_margin = inst->gdr_cached_aabb_extra_margin;
			entry.aabb.pad[0] = 0.0f;
			entry.aabb.pad[1] = 0.0f;
			entry.aabb.pad[2] = 0.0f;
		} else {
			_gdr_fill_instance_aabb_info(inst, entry.aabb);
			inst->gdr_cached_aabb_atlas_offset = entry.aabb.atlas_offset;
			inst->gdr_cached_aabb_surface_offset = entry.aabb.surface_offset;
			inst->gdr_cached_aabb_surface_count = entry.aabb.surface_count;
			inst->gdr_cached_aabb_flags = entry.aabb.flags;
			inst->gdr_cached_aabb_extra_margin = entry.aabb.extra_margin;
			inst->gdr_cached_aabb_key = aabb_key;
			inst->gdr_cached_aabb_valid = true;
		}
		gdr_dirty_instance_upload.push_back(entry);
	}
	gdr_dirty_instance_ids.clear();
}

/**
 * See render_forward_clustered.h: collects dirty local-AABB entries.
 *
 * Purpose: Appends seeded local-AABB ids (spatial activation) to the
 * pre-staged GdrDirtyBounds upload array for the GPU spatial compute pass.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Appends seeded entries to gdr_dirty_bounds_upload and clears
 * gdr_dirty_bounds_ids.
 * Thread safety: Render-thread only.
 * Performance: Linear in seeded ids only; steady-state staged entries skip
 * this pass entirely.
 * Limitations: Caller must have ensured dirty bounds buffer capacity first.
 */
void RenderForwardClustered::_gdr_collect_dirty_bounds() {
	// Entries staged directly during _fill_render_list are already in the
	// upload array; append any seeded ids from the spatial activation pass.
	for (uint32_t id : gdr_dirty_bounds_ids) {
		if (id >= gdr_instance_alive.size() || !gdr_instance_alive[id]) {
			continue;
		}
		GeometryInstanceForwardClustered *inst = gdr_instance_owners[id];
		if (inst == nullptr) {
			continue;
		}
		GdrDirtyBounds entry;
		entry.id = id;
		const AABB &aabb = inst->aabb;
		entry.aabb_min[0] = aabb.position.x;
		entry.aabb_min[1] = aabb.position.y;
		entry.aabb_min[2] = aabb.position.z;
		entry.aabb_max[0] = aabb.position.x + aabb.size.x;
		entry.aabb_max[1] = aabb.position.y + aabb.size.y;
		entry.aabb_max[2] = aabb.position.z + aabb.size.z;
		entry.pad = 0u;
		gdr_dirty_bounds_upload.push_back(entry);
	}
	gdr_dirty_bounds_ids.clear();
}

/**
 * Collects dirty surface metadata into the upload array.
 *
 * Purpose: Packs changed surface state into GdrDirtySurface entries and clears
 * dirty flags/lists.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears gdr_dirty_surface_ids, clears surface dirty flags and
 * fills gdr_dirty_surface_upload.
 * Thread safety: Render-thread only.
 * Performance: Linear in dirty surface count; skips stale/freed ids.
 * Limitations: Caller must have ensured dirty buffer capacity first.
 */
void RenderForwardClustered::_gdr_collect_dirty_surfaces() {
	gdr_dirty_surface_upload.clear();
	for (uint32_t id : gdr_dirty_surface_ids) {
		if (id >= gdr_surface_alive.size() || !gdr_surface_alive[id]) {
			continue;
		}
		GeometryInstanceSurfaceDataCache *surface = gdr_surface_owners[id];
		if (surface == nullptr) {
			continue;
		}
		surface->gdr_surface_dirty = false;
		GdrDirtySurface entry;
		entry.id = id;
		GdrSurfaceMeta &m = entry.meta;
		if (surface->uses_compressed_attributes) {
			m.compressed_aabb_position[0] = surface->compressed_aabb.position.x;
			m.compressed_aabb_position[1] = surface->compressed_aabb.position.y;
			m.compressed_aabb_position[2] = surface->compressed_aabb.position.z;
			m.compressed_aabb_position[3] = 0.0f;
			m.compressed_aabb_size[0] = surface->compressed_aabb.size.x;
			m.compressed_aabb_size[1] = surface->compressed_aabb.size.y;
			m.compressed_aabb_size[2] = surface->compressed_aabb.size.z;
			m.uv_scale[0] = surface->compressed_uv_scale.x;
			m.uv_scale[1] = surface->compressed_uv_scale.y;
			m.uv_scale[2] = surface->compressed_uv_scale.z;
			m.uv_scale[3] = surface->compressed_uv_scale.w;
		} else {
			m.compressed_aabb_position[0] = 0.0f;
			m.compressed_aabb_position[1] = 0.0f;
			m.compressed_aabb_position[2] = 0.0f;
			m.compressed_aabb_position[3] = 0.0f;
			m.compressed_aabb_size[0] = 1.0f;
			m.compressed_aabb_size[1] = 1.0f;
			m.compressed_aabb_size[2] = 1.0f;
			m.uv_scale[0] = 0.0f;
			m.uv_scale[1] = 0.0f;
			m.uv_scale[2] = 0.0f;
			m.uv_scale[3] = 0.0f;
		}
		m.material_feedback_index = UINT32_MAX;
#ifdef MODULE_TEXTURE_STREAMING_ENABLED
		if (surface->material->material_feedback_rid.is_valid()) {
			m.material_feedback_index = TextureStreaming::get_singleton()->feedback_buffer_material_index(surface->material->material_feedback_rid);
		}
#endif
		surface->gdr_desc_material_feedback_valid = m.material_feedback_index != UINT32_MAX;
		_gdr_fill_surface_lod_profile(surface, entry.lod);
		gdr_dirty_surface_upload.push_back(entry);
	}
	gdr_dirty_surface_ids.clear();
}

/**
 * See render_forward_clustered.h: fills the static GPU LOD profile for one
 * surface cache element.
 *
 * Purpose: Copies Mesh::Surface LOD edge lengths and combined-index-buffer
 * ranges into the profile uploaded with the surface metadata slot; unsupported
 * surfaces store level_count = 0 so cull.glsl leaves their command unchanged.
 * Parameters: p_surface - surface cache element; r_profile - destination
 * profile record.
 * Returns: Nothing.
 * Side effects: Overwrites r_profile.
 * Thread safety: Render-thread only.
 * Performance: O(number of LODs); only runs when surface metadata is uploaded.
 * Limitations: Mirrors the supported-level limit in mesh_surface_has_gpu_lod().
 */
void RenderForwardClustered::_gdr_fill_surface_lod_profile(const GeometryInstanceSurfaceDataCache *p_surface, GdrLodProfile &r_profile) const {
	r_profile = GdrLodProfile();
	if (p_surface == nullptr || p_surface->surface == nullptr) {
		return;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint32_t level_count = 0;
	if (!mesh_storage->mesh_surface_get_gpu_lod_profile(p_surface->surface, level_count, r_profile.edge_length, r_profile.index_count, r_profile.first_index)) {
		return;
	}
	r_profile.level_count = level_count;
}

/**
 * Uploads collected dirty metadata and element descriptors to the GPU.
 *
 * Purpose: Performs the host-to-GPU buffer updates before compute dispatch,
 * skipping the descriptor upload when the descriptors are unchanged from the
 * previous frame (common in static scenes).
 * Parameters: p_descriptor_count - number of element descriptors to upload.
 * Returns: Nothing.
 * Side effects: Calls buffer_update on dirty and descriptor buffers when
 * non-empty/changed.
 * Thread safety: Render-thread only.
 * Performance: Dirty updates skipped when empty; descriptor upload is one
 * memcmp against the previous frame's copy on the fast path.
 * Limitations: Requires upload arrays/buffers to be sized and populated.
 */
void RenderForwardClustered::_gdr_upload_prep_inputs(RenderListType p_render_list, uint32_t p_descriptor_count) {
	if (!gdr_dirty_instance_upload.is_empty()) {
		RD::get_singleton()->buffer_update(gdr_dirty_instance_buffer, 0, gdr_dirty_instance_upload.size() * sizeof(GdrDirtyInstance), gdr_dirty_instance_upload.ptr());
	}
	if (!gdr_dirty_surface_upload.is_empty()) {
		RD::get_singleton()->buffer_update(gdr_dirty_surface_buffer, 0, gdr_dirty_surface_upload.size() * sizeof(GdrDirtySurface), gdr_dirty_surface_upload.ptr());
	}
	if (!gdr_dirty_bounds_upload.is_empty()) {
		RD::get_singleton()->buffer_update(gdr_dirty_bounds_buffer, 0, gdr_dirty_bounds_upload.size() * sizeof(GdrDirtyBounds), gdr_dirty_bounds_upload.ptr());
	}
	if (p_descriptor_count > 0) {
		const uint32_t descriptor_bytes = p_descriptor_count * sizeof(GdrElementDesc);
		LocalVector<GdrElementDesc> &shadow = gdr_element_desc_gpu_shadows[p_render_list];
		const bool descriptors_changed = !gdr_element_desc_gpu_valid[p_render_list] ||
				shadow.size() != p_descriptor_count ||
				memcmp(shadow.ptr(), gdr_element_desc_upload.ptr(), descriptor_bytes) != 0;
		if (descriptors_changed) {
			RD::get_singleton()->buffer_update(gdr_element_desc_buffers[p_render_list], 0, descriptor_bytes, gdr_element_desc_upload.ptr());
			shadow.resize(p_descriptor_count);
			memcpy(shadow.ptr(), gdr_element_desc_upload.ptr(), descriptor_bytes);
			gdr_element_desc_gpu_valid[p_render_list] = true;
		}
	}
}

/**
 * Dispatches the instance-prep compute passes for a render-list fill.
 *
 * Purpose: Runs dirty scatter passes (modes 0/1/3), the optional GPU spatial
 * world-AABB pass (mode 4), and the InstanceData build pass (mode 2) using the
 * cached compute pipeline and uniform set.
 * Parameters: p_render_list - render list; p_offset - output/descriptor base
 * index for mode 2; p_element_total - number of elements to expand.
 * Returns: Nothing.
 * Side effects: Records compute dispatches writing metadata, spatial bounds
 * and output instance buffers.
 * Thread safety: Render-thread only.
 * Performance: Up to five dispatches per fill; zero when nothing to do.
 * Limitations: Requires prep buffers, pipeline and uniform set valid.
 */
void RenderForwardClustered::_gdr_dispatch_prep_compute(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total) {
	const bool has_dirty_instances = !gdr_dirty_instance_upload.is_empty();
	const bool has_dirty_surfaces = !gdr_dirty_surface_upload.is_empty();
	const bool has_dirty_bounds = !gdr_dirty_bounds_upload.is_empty();
	if (!has_dirty_instances && !has_dirty_surfaces && !has_dirty_bounds && p_element_total == 0) {
		return;
	}

	const RID output_buffer = scene_state.instance_buffer[p_render_list]._get(0u);
	const RID uniform_set = _gdr_get_prep_uniform_set(p_render_list, output_buffer);
	if (!uniform_set.is_valid()) {
		return;
	}

	// 1. Scatter dirty metadata first so the build pass sees the latest values.
	if (has_dirty_instances || has_dirty_surfaces) {
		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_prep_pipeline);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
		if (has_dirty_instances) {
			GdrPrepParams params = { 0u, uint32_t(gdr_dirty_instance_upload.size()), 0u, 0u };
			RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
			RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
		}
		if (has_dirty_surfaces) {
			GdrPrepParams params = { 1u, uint32_t(gdr_dirty_surface_upload.size()), 0u, 0u };
			RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
			RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
		}
		RD::get_singleton()->compute_list_end();
	}

	// 2. GPU spatial bounds: scatter dirty local AABBs (mode 3) and derive
	// world AABBs. Mode 4 is only needed when instance metadata (transform or
	// local AABB) changed; bounds-only animation updates derive world AABBs in
	// mode 3 and skip the per-frame all-instance pass. Run this pass even while
	// GPU culling is temporarily inactive (for example during a layout rebuild):
	// dirty instance uploads store zero world AABBs and rely on this pass, so
	// skipping it would leave those entries unbounded when GPU culling resumes.
	if (_gdr_spatial_stage_ready() && p_render_list == RENDER_LIST_OPAQUE && (has_dirty_bounds || has_dirty_instances)) {
		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_prep_pipeline);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
		if (has_dirty_bounds) {
			GdrPrepParams params = { 3u, uint32_t(gdr_dirty_bounds_upload.size()), 0u, 0u };
			RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
			RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
			if (has_dirty_instances && !gdr_instance_owners.is_empty()) {
				RD::get_singleton()->compute_list_add_barrier(compute_list);
			}
		}
		if (has_dirty_instances && !gdr_instance_owners.is_empty()) {
			GdrPrepParams params = { 4u, uint32_t(gdr_instance_owners.size()), 0u, 0u };
			RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
			RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
		}
		RD::get_singleton()->compute_list_end();
	}

	// 2b. GPU animation skinned AABB derivation: overwrite local/world AABB in
	// the persistent instance metadata from skeleton atlas transforms so GPU
	// culling/LOD use exact GPU-animated bounds.
	if (p_render_list == RENDER_LIST_OPAQUE) {
		_gdr_dispatch_anim_aabb();
	}

	// 3. Expand element descriptors into the dynamic instance buffer.
	if (p_element_total > 0) {
		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, gdr_prep_pipeline);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
		GdrPrepParams params = { 2u, p_element_total, p_offset, 0u };
		RD::get_singleton()->compute_list_set_push_constant(compute_list, &params, sizeof(params));
		RD::get_singleton()->compute_list_dispatch_threads(compute_list, params.count, 1, 1);
		RD::get_singleton()->compute_list_end();
	}
}

/**
 * GPU implementation of per-element instance-data filling.
 *
 * Purpose: Replaces the CPU packing loop with descriptor generation,
 * dirty-metadata uploads and compute expansion into the dynamic instance
 * buffer, preserving CPU-path element_info/repeat semantics.
 * Parameters: p_render_list - target render list; p_render_info - optional
 * render info counters; p_offset - first element offset for append fills;
 * p_max_elements - element count or -1 for the whole list.
 * Returns: Nothing.
 * Side effects: Writes element_info/repeats, updates GDR ids/dirty lists,
 * uploads metadata/descriptors and dispatches compute into the instance buffer.
 * Thread safety: Render-thread only.
 * Performance: Removes per-element CPU InstanceData packing; adds buffer
 * uploads and compute dispatches.
 * Limitations: Float builds only; requires the dynamic instance buffer mapping
 * lifecycle from grow_instance_buffer().
 */
void RenderForwardClustered::_gdr_instance_prep_fill(RenderListType p_render_list, int *p_render_info, uint32_t p_offset, int32_t p_max_elements) {
	GodotProfileZone("RenderForwardClustered::_gdr_instance_prep_fill");
	RenderList *rl = &render_list[p_render_list];
	uint32_t element_total = p_max_elements >= 0 ? uint32_t(p_max_elements) : rl->elements.size();

	rl->element_info.resize(p_offset + element_total);
	scene_state.grow_instance_buffer(p_render_list, p_offset + element_total, p_offset != 0u);

	// If the buffer was replaced or this is the first fill this frame, restart
	// packing from the beginning and advance the dynamic buffer's ring slice.
	if (!scene_state.curr_gpu_ptr[p_render_list] && element_total > 0u) {
		element_total += p_offset;
		p_offset = 0u;
		scene_state.curr_gpu_ptr[p_render_list] = reinterpret_cast<SceneState::InstanceData *>(scene_state.instance_buffer[p_render_list].map_raw_for_upload(0u));
	}

	if (p_render_info) {
		p_render_info[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] += element_total;
	}

	// No elements to pack: leave pending dirty metadata for a later fill.
	if (element_total == 0u) {
		return;
	}

	if (gdr_element_desc_upload.size() < p_offset + element_total) {
		gdr_element_desc_upload.resize(p_offset + element_total);
	}
	gdr_descriptor_build_reused = false;
	_gdr_build_element_descriptors(p_render_list, p_offset, element_total, p_render_info);

	// Grow persistent buffers before collecting dirty metadata so reallocation
	// re-marking is included in this frame's upload lists.
	_gdr_ensure_prep_buffers(
			gdr_instance_owners.size(),
			gdr_surface_owners.size(),
			MAX(gdr_element_desc_upload.size(), p_offset + element_total),
			MAX(gdr_dirty_instance_ids.size(), gdr_instance_alive.size()),
			MAX(gdr_dirty_surface_ids.size(), gdr_surface_alive.size()),
			MAX(gdr_dirty_bounds_upload.size() + gdr_dirty_bounds_ids.size(), gdr_instance_alive.size()));

	_gdr_collect_dirty_instances();
	_gdr_collect_dirty_surfaces();
	_gdr_collect_dirty_bounds();
	_gdr_upload_prep_inputs(p_render_list, gdr_descriptor_build_reused ? 0u : (p_offset + element_total));
	_gdr_dispatch_prep_compute(p_render_list, p_offset, element_total);
	gdr_dirty_bounds_upload.clear();
}

/**
 * Fills per-element instance data for a render list.
 *
 * Purpose: Single boundary that selects the GPU GDR instance-preparation path
 * or the original CPU path based on the stage switch.
 * Parameters: p_render_list - target render list; p_render_info - optional
 * render info counters; p_offset - first element offset for append fills;
 * p_max_elements - element count or -1 for the whole list; p_update_buffer -
 * whether the CPU path must flush the instance buffer.
 * Returns: Nothing.
 * Side effects: Delegates to the selected path, which writes instance data,
 * element info/repeats and render-info counters.
 * Thread safety: Render-thread only.
 * Performance: O(1) dispatch check.
 * Limitations: GPU path requires float InstanceData layouts; double builds
 * use the CPU path.
 */
void RenderForwardClustered::_fill_instance_data(RenderListType p_render_list, int *p_render_info, uint32_t p_offset, int32_t p_max_elements, bool p_update_buffer) {
	GodotProfileZone("RenderForwardClustered::_fill_instance_data");
	RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_FILL_INSTANCE_DATA);
#ifndef REAL_T_IS_DOUBLE
	if (GDR::is_stage_enabled(GDR::STAGE_GPU_INSTANCE_PREP)) {
		// Auto mode avoids compute/upload overhead for small render lists; the
		// whole list uses the same path so the dynamic buffer lifecycle stays
		// consistent across fills.
		const uint32_t list_size = render_list[p_render_list].elements.size();
		if (!(GDR::get_mode() == GDR::MODE_AUTO && list_size < 1024)) {
			_gdr_instance_prep_fill(p_render_list, p_render_info, p_offset, p_max_elements);
			return;
		}
	}
#endif
	_fill_instance_data_cpu(p_render_list, p_render_info, p_offset, p_max_elements, p_update_buffer);
}

void RenderForwardClustered::_fill_instance_data_cpu(RenderListType p_render_list, int *p_render_info, uint32_t p_offset, int32_t p_max_elements, bool p_update_buffer) {
	RenderList *rl = &render_list[p_render_list];
	uint32_t element_total = p_max_elements >= 0 ? uint32_t(p_max_elements) : rl->elements.size();

	rl->element_info.resize(p_offset + element_total);

	// If p_offset == 0, grow_instance_buffer resets and increment the buffer.
	// If this behavior ever changes, _render_shadow_begin may need to change.
	scene_state.grow_instance_buffer(p_render_list, p_offset + element_total, p_offset != 0u);
	if (!scene_state.curr_gpu_ptr[p_render_list] && element_total > 0u) {
		// The old buffer was replaced for another larger one. We must start copying from scratch.
		element_total += p_offset;
		p_offset = 0u;
		scene_state.curr_gpu_ptr[p_render_list] = reinterpret_cast<SceneState::InstanceData *>(scene_state.instance_buffer[p_render_list].map_raw_for_upload(0u));
	}

	if (p_render_info) {
		p_render_info[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] += element_total;
	}

	uint32_t repeats = 0;
	GeometryInstanceSurfaceDataCache *prev_surface = nullptr;
	// The render list is sorted by material/shader, so consecutive elements point
	// at unrelated surface and geometry-instance objects. Running a two-step
	// prefetch pipeline hides the cache-miss latency of the per-element attrs
	// reads (each surface and its owner are touched once per pass).
	if (element_total > 0) {
		GODDEM_PREFETCH_T0(rl->elements[p_offset]);
	}
	if (element_total > 1) {
		GODDEM_PREFETCH_T0(rl->elements[p_offset + 1]);
	}
	for (uint32_t i = 0; i < element_total; i++) {
		GodotProfileZoneGroupedFirst(_fill_element_zone, "fill_instance::transform");
		if (i + 2 < element_total) {
			GODDEM_PREFETCH_T0(rl->elements[i + p_offset + 2]);
		}
		if (i + 1 < element_total) {
			GODDEM_PREFETCH_T0(rl->elements[i + p_offset + 1]->owner);
		}
		GeometryInstanceSurfaceDataCache *surface = rl->elements[i + p_offset];
		GeometryInstanceForwardClustered *inst = surface->owner;

		SceneState::InstanceData instance_data;

		if (likely(inst->store_transform_cache)) {
			RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->transform, instance_data.transform);
			RendererRD::MaterialStorage::store_transform_transposed_3x4(inst->prev_transform, instance_data.prev_transform);

#ifdef REAL_T_IS_DOUBLE
			// Split the origin into two components, the float approximation and the missing precision.
			// In the shader we will combine these back together to restore the lost precision.
			RendererRD::MaterialStorage::split_double(inst->transform.origin.x, &instance_data.transform[3], &instance_data.model_precision[0]);
			RendererRD::MaterialStorage::split_double(inst->transform.origin.y, &instance_data.transform[7], &instance_data.model_precision[1]);
			RendererRD::MaterialStorage::split_double(inst->transform.origin.z, &instance_data.transform[11], &instance_data.model_precision[2]);
			RendererRD::MaterialStorage::split_double(inst->prev_transform.origin.x, &instance_data.prev_transform[3], &instance_data.prev_model_precision[0]);
			RendererRD::MaterialStorage::split_double(inst->prev_transform.origin.y, &instance_data.prev_transform[7], &instance_data.prev_model_precision[1]);
			RendererRD::MaterialStorage::split_double(inst->prev_transform.origin.z, &instance_data.prev_transform[11], &instance_data.prev_model_precision[2]);
#endif
		} else {
			RendererRD::MaterialStorage::store_transform_transposed_3x4(Transform3D(), instance_data.transform);
			RendererRD::MaterialStorage::store_transform_transposed_3x4(Transform3D(), instance_data.prev_transform);
#ifdef REAL_T_IS_DOUBLE
			memset(instance_data.model_precision, 0, sizeof(instance_data.model_precision));
			memset(instance_data.prev_model_precision, 0, sizeof(instance_data.prev_model_precision));
#endif
		}

		GodotProfileZoneGrouped(_fill_element_zone, "fill_instance::attrs");
		instance_data.flags = inst->flags_cache;
		instance_data.gi_offset = inst->gi_offset_cache;
		instance_data.layer_mask = inst->layer_mask;
		instance_data.instance_uniforms_ofs = uint32_t(inst->shader_uniforms_offset);
		instance_data.set_lightmap_uv_scale(inst->lightmap_uv_scale);

		AABB surface_aabb = AABB(Vector3(0.0, 0.0, 0.0), Vector3(1.0, 1.0, 1.0));
		Vector4 uv_scale = Vector4(0.0, 0.0, 0.0, 0.0);
		if (surface->uses_compressed_attributes) {
			surface_aabb = surface->compressed_aabb;
			uv_scale = surface->compressed_uv_scale;
		}

		uint32_t material_feedback_index = UINT32_MAX;
#ifdef MODULE_TEXTURE_STREAMING_ENABLED
		if (surface->material->material_feedback_rid.is_valid()) {
			material_feedback_index = TextureStreaming::get_singleton()->feedback_buffer_material_index(surface->material->material_feedback_rid);
		}
#endif

		instance_data.set_compressed_aabb(surface_aabb);
		instance_data.material_feedback_index = material_feedback_index;
		instance_data.set_uv_scale(uv_scale);

		GodotProfileZoneGrouped(_fill_element_zone, "fill_instance::write");
		scene_state.curr_gpu_ptr[p_render_list][i + p_offset] = instance_data;

		const bool cant_repeat = instance_data.flags & INSTANCE_DATA_FLAG_MULTIMESH || inst->mesh_instance.is_valid();

		if (prev_surface != nullptr && !cant_repeat && prev_surface->sort.sort_key1 == surface->sort.sort_key1 && prev_surface->sort.sort_key2 == surface->sort.sort_key2 && prev_surface->uses_lightmap_specular == surface->uses_lightmap_specular && inst->mirror == prev_surface->owner->mirror && repeats < RenderElementInfo::MAX_REPEATS) {
			//this element is the same as the previous one, count repeats to draw it using instancing
			repeats++;
		} else {
			if (repeats > 0) {
				for (uint32_t j = 1; j <= repeats; j++) {
					rl->element_info[p_offset + i - j].repeat = j;
				}
			}
			repeats = 1;
			if (p_render_info) {
				p_render_info[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]++;
			}
		}

		RenderElementInfo &element_info = rl->element_info[p_offset + i];

		// Manually bit shift and OR the "uses_lightmap_specular" value to avoid redundant memory stores generated by the compiler.
		element_info.value = uint32_t(surface->sort.sort_key1 & 0xFFF) | (uint32_t(surface->uses_lightmap_specular) << 12);

		if (cant_repeat) {
			prev_surface = nullptr;
		} else {
			prev_surface = surface;
		}
	}

	if (repeats > 0) {
		for (uint32_t j = 1; j <= repeats; j++) {
			rl->element_info[p_offset + element_total - j].repeat = j;
		}
	}

	if (p_update_buffer && element_total > 0u) {
		GodotProfileZone("RenderForwardClustered::fill_instance_flush");
		// The dynamic buffer capacity is rounded up to a power of two and can be much
		// larger than the elements written this frame; flush only the range we filled,
		// as Forward Mobile does (see render_forward_mobile.cpp).
		RenderingDevice::get_singleton()->buffer_flush(scene_state.instance_buffer[p_render_list]._get(0u), 0, uint64_t(p_offset + element_total) * sizeof(SceneState::InstanceData));
	}
}

_FORCE_INLINE_ static uint32_t _indices_to_primitives(RSE::PrimitiveType p_primitive, uint32_t p_indices) {
	static const uint32_t divisor[RSE::PRIMITIVE_MAX] = { 1, 2, 1, 3, 1 };
	static const uint32_t subtractor[RSE::PRIMITIVE_MAX] = { 0, 0, 1, 0, 2 };
	return (p_indices - subtractor[p_primitive]) / divisor[p_primitive];
}

/**
 * Returns whether the persistent render-list layout stage can run.
 *
 * Purpose: Central capability gate for `gpu_render_list`; requires float
 * builds, the stage switch and GPU LOD readiness (which itself requires GPU
 * culling/spatial prerequisites and a perspective camera context).
 * Parameters: None.
 * Returns: true when the stage is enabled and GPU LOD prerequisites exist.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Double builds always return false.
 */
bool RenderForwardClustered::_gdr_render_list_cache_stage_ready() const {
#ifdef REAL_T_IS_DOUBLE
	return false;
#else
	return GDR::is_stage_enabled(GDR::STAGE_GPU_RENDER_LIST) && _gdr_gpu_lod_ready();
#endif
}

/**
 * Invalidates the persistent opaque render-list layout cache.
 *
 * Purpose: Clears cached validity and releases cached entries/alpha order when
 * the layout can no longer be reused.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears the cached instance/alpha vectors and marks valid=false.
 * Thread safety: Render-thread only.
 * Performance: O(cached entries); only on invalidation/build failure.
 * Limitations: Does not modify render lists themselves.
 */
void RenderForwardClustered::_gdr_invalidate_render_list_cache() {
	gdr_persistent_render_list_layout.valid = false;
	gdr_persistent_render_list_layout.instances.clear();
	gdr_persistent_render_list_layout.animation_lod_groups.clear();
	gdr_persistent_render_list_layout.animation_lod_part_instances.clear();
	gdr_persistent_render_list_layout.animation_lod_part_lods.clear();
	gdr_persistent_render_list_layout.validation_instances.clear();
	gdr_persistent_render_list_layout.ephemeral_dynamic_indices.clear();
	gdr_persistent_render_list_layout.alpha_traversal_order.clear();
}

/**
 * Queues an instance for cached-layout transform rollover processing.
 *
 * Purpose: Thread-safe add to the pending-transform event list; parallel
 * dirty-update workers and the main thread can both call this for distinct
 * instances while the render thread consumes the list.
 * Parameters: p_instance - geometry instance to queue; ignored when null.
 * Returns: Nothing.
 * Side effects: Adds the instance's intrusive element once under the event
 * list lock.
 * Thread safety: Thread-safe; takes gdr_render_list_event_lock.
 * Performance: One spinlock acquisition per call; no-op if already queued.
 * Limitations: Element must remain alive until removed or instance freed.
 */
void RenderForwardClustered::_gdr_queue_pending_transform_event(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr) {
		return;
	}
	gdr_render_list_event_lock.lock();
	if (!p_instance->gdr_pending_transform_element.in_list()) {
		gdr_pending_transform_list.add(&p_instance->gdr_pending_transform_element);
	}
	gdr_render_list_event_lock.unlock();
}

/**
 * Queues an instance for cached-layout spatial dirty-bounds processing.
 *
 * Purpose: Thread-safe add to the bounds-dirty event list so worker-updated
 * local AABBs can be consumed by the render thread on a cached fill.
 * Parameters: p_instance - geometry instance to queue; ignored when null.
 * Returns: Nothing.
 * Side effects: Adds the instance's intrusive element once under the event
 * list lock.
 * Thread safety: Thread-safe; takes gdr_render_list_event_lock.
 * Performance: One spinlock acquisition per call; no-op if already queued.
 * Limitations: Element must remain alive until removed or instance freed.
 */
void RenderForwardClustered::_gdr_queue_pending_bounds_event(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr) {
		return;
	}
	gdr_render_list_event_lock.lock();
	if (!p_instance->gdr_bounds_dirty_element.in_list()) {
		gdr_bounds_dirty_list.add(&p_instance->gdr_bounds_dirty_element);
	}
	gdr_render_list_event_lock.unlock();
}

/**
 * Removes an instance from the pending-transform event list.
 *
 * Purpose: Thread-safe cleanup when rollover is consumed by a fill or when
 * the instance is freed, preventing stale intrusive elements from being
 * processed later.
 * Parameters: p_instance - geometry instance to remove; ignored when null.
 * Returns: Nothing.
 * Side effects: Removes the element if currently linked, under the event
 * list lock.
 * Thread safety: Thread-safe; takes gdr_render_list_event_lock.
 * Performance: One spinlock acquisition; no-op when not queued.
 * Limitations: Caller must not access the instance concurrently with free.
 */
void RenderForwardClustered::_gdr_remove_pending_transform_event(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr) {
		return;
	}
	gdr_render_list_event_lock.lock();
	if (p_instance->gdr_pending_transform_element.in_list()) {
		p_instance->gdr_pending_transform_element.remove_from_list();
	}
	gdr_render_list_event_lock.unlock();
}

/**
 * Removes an instance from the dirty-bounds event list.
 *
 * Purpose: Thread-safe cleanup when bounds dirtiness is consumed by a fill or
 * when the instance is freed.
 * Parameters: p_instance - geometry instance to remove; ignored when null.
 * Returns: Nothing.
 * Side effects: Removes the element if currently linked, under the event
 * list lock.
 * Thread safety: Thread-safe; takes gdr_render_list_event_lock.
 * Performance: One spinlock acquisition; no-op when not queued.
 * Limitations: Caller must not access the instance concurrently with free.
 */
void RenderForwardClustered::_gdr_remove_pending_bounds_event(GeometryInstanceForwardClustered *p_instance) {
	if (p_instance == nullptr) {
		return;
	}
	gdr_render_list_event_lock.lock();
	if (p_instance->gdr_bounds_dirty_element.in_list()) {
		p_instance->gdr_bounds_dirty_element.remove_from_list();
	}
	gdr_render_list_event_lock.unlock();
}

/**
 * Returns whether an instance has a permanent dynamic classification source.
 *
 * Purpose: Separates cached entries whose `is_dynamic` value is stable absent
 * generation-tracked setter changes from ephemeral entries that depend on
 * transform-status/recently-transformed timing and need per-frame validation.
 * Parameters: p_instance - cached geometry instance; must be non-null.
 * Returns: true when mesh instance, skeleton or GPU attachment source is
 * active.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Three RID validity checks.
 * Limitations: Mirrors the non-ephemeral terms of
 * _gdr_cached_instance_is_dynamic(); keep both in sync.
 */
bool RenderForwardClustered::_gdr_cached_instance_has_permanent_dynamic_source(const GeometryInstanceForwardClustered *p_instance) const {
	return p_instance->mesh_instance.is_valid() || p_instance->gdr_skeleton_rid.is_valid() || p_instance->gdr_attachment_enabled;
}

/**
 * Recomputes an instance's dynamic classification for cached-layout checks.
 *
 * Purpose: Mirrors `_fill_render_list`'s `is_dynamic` rule so cached frames can
 * detect transform/status/timing changes that would flip descriptor flags or
 * motion-list membership even though the global layout generations did not
 * change. Uses only per-instance fields; no surface walk.
 * Parameters: p_instance - cached geometry instance; p_frame - current
 * rasterizer frame number.
 * Returns: true when the instance is dynamic under the fill rule.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1); one multimesh motion-vector query only for multimesh
 * owners.
 * Limitations: Mirrors the current fill rule; keep in sync if that rule
 * changes.
 */
bool RenderForwardClustered::_gdr_cached_instance_is_dynamic(const GeometryInstanceForwardClustered *p_instance, uint64_t p_frame) const {
	const bool transform_changed = p_instance->transform_status == GeometryInstanceForwardClustered::TransformStatus::MOVED;
	const bool has_mesh_instance = p_instance->mesh_instance.is_valid();
	const bool has_skeleton = p_instance->gdr_skeleton_rid.is_valid();
	const bool recently_transformed = p_instance->prev_transform_change_frame != 0xFFFFFFFFULL &&
			p_frame >= p_instance->prev_transform_change_frame &&
			p_frame - p_instance->prev_transform_change_frame < 60u;
	const bool has_gdr_attachment = p_instance->gdr_attachment_enabled;
	const bool uses_particles = p_instance->base_flags & INSTANCE_DATA_FLAG_PARTICLES;
	const bool is_multimesh_with_motion = !uses_particles && (p_instance->base_flags & INSTANCE_DATA_FLAG_MULTIMESH) &&
			RendererRD::MeshStorage::get_singleton()->_multimesh_uses_motion_vectors_offsets(p_instance->data->base);
	return transform_changed || has_mesh_instance || has_skeleton || has_gdr_attachment || recently_transformed || uses_particles || is_multimesh_with_motion;
}

/**
 * Recomputes an instance's expected fill flags for cached-layout checks.
 *
 * Purpose: Mirrors the non-GI, non-fade path of `_fill_render_list`'s
 * `flags_cache` computation (base flags, non-uniform scale, forced/parent fade
 * alpha and optional dynamic bit) so cached entries detect any flag change
 * without walking surfaces.
 * Parameters: p_instance - cached geometry instance; p_using_motion_pass -
 * motion-pass mode (dynamic bit omitted, motion-list membership used instead);
 * p_is_dynamic - dynamic classification from the helper above.
 * Returns: Expected flags_cache value.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(1).
 * Limitations: Valid only for instances accepted by the cache eligibility gate
 * (no fade, lightmap, VoxelGI, SDFGI or GI-buffer flags).
 */
uint32_t RenderForwardClustered::_gdr_cached_instance_expected_flags(const GeometryInstanceForwardClustered *p_instance, bool p_using_motion_pass, bool p_is_dynamic) const {
	uint32_t flags = p_instance->base_flags;
	if (p_instance->non_uniform_scale) {
		flags |= INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE;
	}
	const float fade_alpha = 1.0f * (p_instance->force_alpha * p_instance->parent_fade_alpha);
	flags = (flags & ~uint32_t(INSTANCE_DATA_FLAGS_FADE_MASK)) | (uint32_t(fade_alpha * 255.0f) << INSTANCE_DATA_FLAGS_FADE_SHIFT);
	if (!p_using_motion_pass && p_is_dynamic) {
		flags |= INSTANCE_DATA_FLAGS_DYNAMIC;
	}
	return flags;
}

/**
 * Validates one instance and computes its cached aggregated LOD thresholds.
 *
 * Purpose: Implements the conservative per-instance eligibility gate for the
 * persistent render-list layout and derives per-level required edge lengths
 * that reproduce `_fill_render_list`'s minimum mesh LOD across all surfaces
 * without walking surfaces on cached frames. Accepts plain mesh, ordinary 3D
 * MultiMesh and particle instances (indirect/2D MultiMesh, fade, lightmaps,
 * VoxelGI and LOD level caps above GDR_RENDER_LIST_MAX_LOD_LEVELS are
 * rejected); MultiMesh/particle count and transform-set changes are validated
 * per cached frame. Transform/AABB changes are allowed and validated per
 * cached frame.
 * Parameters: p_instance - geometry instance to validate; r_entry - output
 * cache entry rewritten on success.
 * Returns: true when the instance is eligible and r_entry was populated.
 * Side effects: Writes r_entry fields.
 * Thread safety: Render-thread only.
 * Performance: O(surfaces * lod cap) only on cache-build frames.
 * Limitations: Assumes the caller already checked stage readiness and camera
 * orthogonality; surfaces must be alive on the render thread.
 */
bool RenderForwardClustered::_gdr_build_cached_render_list_instance(GeometryInstanceForwardClustered *p_instance, GdrRenderListInstanceEntry &r_entry) const {
	r_entry = GdrRenderListInstanceEntry();
	if (p_instance == nullptr || p_instance->data == nullptr) {
		return false;
	}
	const RSE::InstanceType base_type = p_instance->data->base_type;
	if (base_type != RSE::INSTANCE_MESH && base_type != RSE::INSTANCE_MULTIMESH && base_type != RSE::INSTANCE_PARTICLES) {
		return false;
	}
	if (p_instance->base_flags & (INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT | INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D)) {
		return false;
	}
	if (p_instance->fade_near || p_instance->fade_far || p_instance->force_alpha != 1.0f || p_instance->parent_fade_alpha != 1.0f) {
		return false;
	}
	if (p_instance->lightmap_instance.is_valid() || p_instance->lightmap_sh != nullptr) {
		return false;
	}
	for (uint32_t i = 0; i < MAX_VOXEL_GI_INSTANCESS_PER_INSTANCE; i++) {
		if (p_instance->voxel_gi_instances[i].is_valid()) {
			return false;
		}
	}
	r_entry.instance = p_instance;
	r_entry.instance_count = p_instance->instance_count;
	r_entry.transforms_uniform_set = p_instance->transforms_uniform_set;
	GeometryInstanceSurfaceDataCache *surf = p_instance->surface_caches;
	if (surf == nullptr) {
		r_entry.has_surfaces = false;
		return true;
	}
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint32_t min_lod_count = UINT32_MAX;
	while (surf != nullptr) {
		if (surf->surface == nullptr) {
			return false;
		}
		min_lod_count = MIN(min_lod_count, mesh_storage->mesh_surface_get_lod_count(surf->surface));
		surf = surf->next;
	}
	if (min_lod_count == UINT32_MAX || min_lod_count > GDR_RENDER_LIST_MAX_LOD_LEVELS) {
		return false;
	}
	r_entry.has_surfaces = true;
	r_entry.lod_level_cap = min_lod_count;
	if (min_lod_count == 0) {
		return true;
	}
	surf = p_instance->surface_caches;
	while (surf != nullptr) {
		float prefix_max = 0.0f;
		for (uint32_t k = 0; k < min_lod_count; k++) {
			prefix_max = MAX(prefix_max, mesh_storage->mesh_surface_get_lod_edge_length(surf->surface, k));
			r_entry.lod_required_edge[k] = MAX(r_entry.lod_required_edge[k], prefix_max);
		}
		surf = surf->next;
	}
	return true;
}

/**
 * Validates whether the persistent opaque render-list layout is reusable.
 *
 * Purpose: Checks stage readiness, pass/camera-independent parameters,
 * layout/state/input generations, cached build parameters and the compact
 * cached instance pointer order. Entries without a permanent dynamic source
 * are additionally rechecked for dynamic/mirror/flags state; every other
 * flag-affecting input is guarded by generation bumps in instance setters so
 * a cached frame avoids touching every instance object.
 * Parameters: p_render_data - current render data; p_pass_mode - fill pass
 * mode; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - fill parameters.
 * Returns: true when the cached layout may be reused this frame.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: O(instances) contiguous pointer compare plus O(ephemeral
 * entries) per cached frame.
 * Limitations: Mirrors build-time eligibility and fill validation rules; keep
 * in sync with `_fill_render_list` and instance setters.
 */
bool RenderForwardClustered::_gdr_validate_cached_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass) const {
	GodotProfileZone("GDR validate cached list");
	if (!_gdr_render_list_cache_stage_ready()) {
		return false;
	}
	const GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	if (!cache.valid || p_render_data == nullptr || p_render_data->scene_data == nullptr || p_render_data->instances == nullptr) {
		return false;
	}
	if (p_pass_mode != PASS_MODE_COLOR || p_using_sdfgi || p_using_opaque_gi) {
		return false;
	}
	const RenderSceneDataRD *scene_data = p_render_data->scene_data;
	if (scene_data->cam_orthogonal || !gdr_render_list_gpu_lod_active[RENDER_LIST_OPAQUE]) {
		return false;
	}
	if (cache.layout_generation != gdr_layout_generation || cache.state_generation != gdr_render_state_generation ||
			cache.input_generation != gdr_list_input_generation) {
		return false;
	}
	if (cache.lod_distance_multiplier != scene_data->lod_distance_multiplier ||
			cache.screen_mesh_lod_threshold != scene_data->screen_mesh_lod_threshold ||
			cache.using_motion_pass != p_using_motion_pass) {
		return false;
	}
	const bool track_animation_lod = GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) && GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD);
	if (cache.track_animation_lod != track_animation_lod) {
		return false;
	}
	const int instance_count = (int)p_render_data->instances->size();
	if ((int)cache.instances.size() != instance_count || (int)cache.validation_instances.size() != instance_count) {
		return false;
	}
	if (!p_render_data->instances->equals_prefix(cache.validation_instances.ptr(), uint64_t(instance_count))) {
		return false;
	}
	const uint64_t frame = RSG::rasterizer->get_frame_number();
	for (uint32_t index : cache.ephemeral_dynamic_indices) {
		if (index >= (uint32_t)instance_count) {
			return false;
		}
		const GdrRenderListInstanceEntry &entry = cache.instances[index];
		const GeometryInstanceForwardClustered *inst = entry.instance;
		const bool is_dynamic = _gdr_cached_instance_is_dynamic(inst, frame);
		if (entry.is_dynamic != is_dynamic || entry.mirror != inst->mirror ||
				entry.instance_count != inst->instance_count ||
				entry.transforms_uniform_set != inst->transforms_uniform_set ||
				inst->gdr_opaque_flags_cache != _gdr_cached_instance_expected_flags(inst, p_using_motion_pass, is_dynamic)) {
			return false;
		}
	}
	return true;
}

/**
 * Refreshes depths and LOD indices of instances that own alpha-list elements.
 *
 * Purpose: Reproduces the full fill's `inst->depth` and per-surface
 * `sort.lod_index` values for every cached alpha element so the caller's
 * reverse-depth/priority alpha sort and alpha draws match a full fill without
 * recomputing opaque/motion instances whose sorts are skipped on cached
 * frames. This is required for transparent-only MeshInstance3D and MultiMesh
 * owners whose surfaces carry LODs.
 * Parameters: p_scene_data - current scene camera data providing origins,
 * LOD multiplier and screen LOD threshold.
 * Returns: Nothing.
 * Side effects: Writes inst->depth for alpha owner instances and
 * surf->sort.lod_index for every cached alpha surface.
 * Thread safety: Render-thread only.
 * Performance: O(alpha elements); one depth update per owner and inline LOD
 * arithmetic only for surfaces carrying LODs.
 * Limitations: Requires cache.alpha_traversal_order to be populated; visible
 * primitive counts remain the cached full-fill estimate.
 */
void RenderForwardClustered::_gdr_refresh_cached_render_list_alpha_depths(const RenderSceneDataRD *p_scene_data) {
	GodotProfileZone("GDR refresh cached alpha depths");
	const GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	const Vector3 cam_origin = p_scene_data->cam_transform.origin;
	const Vector3 lod_camera_position = p_scene_data->main_cam_transform.origin;
	const float screen_mesh_lod_threshold = p_scene_data->screen_mesh_lod_threshold;
	const float lod_distance_multiplier = p_scene_data->lod_distance_multiplier;
	GeometryInstanceForwardClustered *last_owner = nullptr;
	for (uint32_t i = 0; i < cache.alpha_traversal_order.size(); i++) {
		GeometryInstanceSurfaceDataCache *surf = cache.alpha_traversal_order[i];
		if (surf == nullptr) {
			continue;
		}
		GeometryInstanceForwardClustered *inst = surf->owner;
		if (inst == nullptr) {
			continue;
		}
		if (inst != last_owner) {
			last_owner = inst;
			Vector3 center = inst->transform.origin;
			if (inst->use_aabb_center) {
				center = inst->transformed_aabb.position + (inst->transformed_aabb.size * 0.5f);
			}
			inst->depth = cam_origin.distance_to(center) - inst->sorting_offset;
		}
		if (screen_mesh_lod_threshold > 0.0 && mesh_storage->mesh_surface_has_lod(surf->surface)) {
			const Vector3 aabb_min = inst->transformed_aabb.position;
			const Vector3 aabb_max = inst->transformed_aabb.position + inst->transformed_aabb.size;
			const Vector3 surface_distance = Vector3(0.0f, 0.0f, 0.0f).max(aabb_min - lod_camera_position).max(lod_camera_position - aabb_max);
			const float lod_distance = surface_distance.length();
			uint32_t indices = 0;
			surf->sort.lod_index = mesh_storage->mesh_surface_get_lod(surf->surface, inst->lod_model_scale * inst->lod_bias, lod_distance * lod_distance_multiplier, screen_mesh_lod_threshold, indices);
		} else {
			surf->sort.lod_index = 0;
		}
	}
}

/**
 * Tests one cached skinned part AABB against the animation-LOD frustum.
 *
 * Purpose: Shared per-part visibility test for cached animation-LOD refresh;
 * uses precomputed per-plane vertex signs to keep the arithmetic bitwise
 * equivalent to the original corner selection without per-plane branches.
 * Parameters: p_aabb - transformed instance AABB; p_planes - six camera
 * frustum planes; p_vertex_signs - per-plane corner sign vectors;
 * p_frustum_valid - false returns true (conservative visible).
 * Returns: true when no frustum plane rejects the AABB.
 * Side effects: None.
 * Thread safety: Render-thread only.
 * Performance: Up to six plane tests with early exit on first rejection.
 * Limitations: Requires six valid planes and matching sign vectors when
 * p_frustum_valid is true.
 */
_FORCE_INLINE_ bool RenderForwardClustered::_gdr_animation_lod_part_visible(const AABB &p_aabb, const Plane *p_planes, const Vector3 *p_vertex_signs, bool p_frustum_valid) const {
	if (!p_frustum_valid) {
		return true;
	}
	const Vector3 half_extents = p_aabb.size * 0.5f;
	const Vector3 frustum_center = p_aabb.position + half_extents;
	for (uint32_t plane_index = 0; plane_index < 6; plane_index++) {
		const Plane &plane = p_planes[plane_index];
		const Vector3 &sign = p_vertex_signs[plane_index];
		const Vector3 test_point(
				frustum_center.x + sign.x * half_extents.x,
				frustum_center.y + sign.y * half_extents.y,
				frustum_center.z + sign.z * half_extents.z);
		if (plane.is_point_over(test_point)) {
			return false;
		}
	}
	return true;
}

/**
 * Refreshes animation-LOD visibility/levels for cached skinned instances.
 *
 * Purpose: Reproduces the full fill's animation-LOD snapshot touches from
 * cached per-instance LOD thresholds and current camera LOD parameters so
 * throttled animation scheduling stays identical when the render-list layout
 * cache is reused.
 * Parameters: p_scene_data - current scene camera/LOD data.
 * Returns: Nothing.
 * Side effects: Touches MeshStorage skeleton animation-LOD publish state.
 * Thread safety: Render-thread only.
 * Performance: O(skinned parts * 6 frustum planes + visible parts * lod cap),
 * with early exit for visible level-0 skeletons and no non-skinned scan;
 * off-screen parts skip distance/LOD math entirely.
 * Limitations: Runs only when the GPU animation and animation-LOD stages are
 * active; camera frustum planes must remain available.
 */
void RenderForwardClustered::_gdr_refresh_cached_render_list_animation_lod(const RenderSceneDataRD *p_scene_data) {
	GodotProfileZone("GDR refresh cached animation lod");
	const GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	const Vector<Plane> animation_lod_planes = p_scene_data->cam_projection.get_projection_planes(p_scene_data->cam_transform);
	const bool animation_lod_frustum_valid = animation_lod_planes.size() == 6;
	const Plane *planes = animation_lod_planes.ptr();
	// Precompute the per-plane most-negative vertex signs so the per-part test
	// avoids three branches per plane while keeping the original arithmetic.
	Vector3 plane_vertex_signs[6];
	if (animation_lod_frustum_valid) {
		for (uint32_t plane_index = 0; plane_index < 6; plane_index++) {
			const Vector3 &normal = planes[plane_index].normal;
			plane_vertex_signs[plane_index] = Vector3(
					normal.x > 0.0f ? -1.0f : 1.0f,
					normal.y > 0.0f ? -1.0f : 1.0f,
					normal.z > 0.0f ? -1.0f : 1.0f);
		}
	}
	const Vector3 cam_origin = p_scene_data->cam_transform.origin;
	const float lod_distance_multiplier = p_scene_data->lod_distance_multiplier;
	const float screen_threshold = p_scene_data->screen_mesh_lod_threshold;
	const GeometryInstanceForwardClustered *const *part_instances = cache.animation_lod_part_instances.ptr();
	for (uint32_t group_index = 0; group_index < cache.animation_lod_groups.size(); group_index++) {
		const GdrRenderListAnimationLodGroup &group = cache.animation_lod_groups[group_index];
		const uint32_t part_end = group.first_part + group.part_count;
		bool any_visible = false;
		uint32_t best_lod_level = UINT32_MAX;
		for (uint32_t part_index = group.first_part; part_index < part_end; part_index++) {
			if (part_index + 2 < part_end) {
				const GeometryInstanceForwardClustered *prefetch_inst = part_instances[part_index + 2];
				GODDEM_PREFETCH_T0(prefetch_inst);
				GODDEM_PREFETCH_T0(&prefetch_inst->transformed_aabb);
			}
			const GeometryInstanceForwardClustered *inst = part_instances[part_index];
			const AABB &aabb = inst->transformed_aabb;
			// Frustum classification first: invisible parts (the majority of a
			// large crowd outside the camera view) cannot lower a skeleton's
			// visible LOD, so skip their distance/LOD math entirely.
			if (!_gdr_animation_lod_part_visible(aabb, planes, plane_vertex_signs, animation_lod_frustum_valid)) {
				continue;
			}
			any_visible = true;
			if (screen_threshold <= 0.0f) {
				best_lod_level = 0;
				break;
			}
			const GdrRenderListAnimationLodLod &lod = cache.animation_lod_part_lods[part_index];
			const Vector3 aabb_min = aabb.position;
			const Vector3 aabb_max = aabb.position + aabb.size;
			const Vector3 surface_distance = Vector3(0.0f, 0.0f, 0.0f).max(aabb_min - cam_origin).max(cam_origin - aabb_max);
			const float lod_distance = surface_distance.length();
			const float model_scale = inst->lod_model_scale * inst->lod_bias;
			const float distance_threshold = lod_distance * lod_distance_multiplier;
			uint32_t lod_level = 0;
			// Only levels below the current best can lower the group's effective
			// level. Capping the probe at best_lod_level keeps the exact minimum
			// (passing every probe means this part is at least as coarse as the
			// best already found) while avoiding unnecessary checks once a level
			// 1 part has been seen.
			const uint32_t probe_cap = MIN(lod.lod_level_cap, best_lod_level);
			for (uint32_t k = 0; k < probe_cap; k++) {
				const float screen_size = lod.lod_required_edge[k] * model_scale / distance_threshold;
				if (screen_size > screen_threshold) {
					break;
				}
				lod_level = k + 1;
			}
			if (lod_level < best_lod_level) {
				best_lod_level = lod_level;
			}
			if (best_lod_level == 0) {
				// Level 0 is the minimum possible; remaining parts of this
				// skeleton cannot lower it and visibility is already proven.
				break;
			}
		}
		if (any_visible) {
			mesh_storage->skeleton_animation_lod_touch(group.skeleton_rid, best_lod_level);
		}
	}
}

/**
 * Refreshes the parts of a reused cached layout that remain per-frame.
 *
 * Purpose: Processes transform-rollover and spatial dirty-bounds event lists
 * filtered by the cached membership epoch, updates depths only for alpha-list
 * owner instances and touches animation-LOD visibility/levels from cached
 * thresholds. Opaque/motion instance state and surface descriptor fields stay
 * frozen while the cache is valid.
 * Parameters: p_scene_data - current scene camera/projection/LOD data;
 * p_track_animation_lod - whether animation-LOD publishing runs;
 * p_frame - rasterizer frame.
 * Returns: Nothing.
 * Side effects: Updates pending instances' previous transform/dirty state and
 * queues bounds, updates alpha-owner depths and touches skeleton animation-LOD
 * entries.
 * Thread safety: Render-thread only.
 * Performance: O(alpha elements + pending events + cached animation-LOD parts
 * * lod cap).
 * Limitations: Requires a prior successful validation of the cached layout.
 */
void RenderForwardClustered::_gdr_refresh_cached_render_list_frame(const RenderSceneDataRD *p_scene_data, bool p_track_animation_lod, uint64_t p_frame) {
	GodotProfileZone("GDR refresh cached pending events");
	const GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	uint32_t transform_walked = 0;
	uint32_t transform_processed = 0;
	uint32_t bounds_walked = 0;
	uint32_t bounds_processed = 0;
	gdr_render_list_event_lock.lock();
	SelfList<GeometryInstanceForwardClustered> *elem = gdr_pending_transform_list.first();
	while (elem != nullptr) {
		transform_walked++;
		SelfList<GeometryInstanceForwardClustered> *next = elem->next();
		GeometryInstanceForwardClustered *inst = elem->self();
		if (inst->gdr_render_list_cache_epoch != cache.epoch ||
				inst->transform_status == GeometryInstanceForwardClustered::TransformStatus::NONE) {
			// Stale epoch entries and settled transforms have no cached-fill
			// rollover work left; leaving them linked made this walk grow with
			// total spawn history instead of active per-frame transforms.
			elem->remove_from_list();
		} else if (p_frame > inst->prev_transform_change_frame && inst->prev_transform_change_frame) {
			// Mirror the full fill's previous-transform rollover so motion
			// vectors keep a one-frame-old transform and metadata is re-uploaded.
			inst->prev_transform = inst->transform;
			inst->transform_status = GeometryInstanceForwardClustered::TransformStatus::NONE;
			if (inst->gdr_instance_id != UINT32_MAX) {
				_gdr_mark_instance_dirty(inst);
			}
			elem->remove_from_list();
			transform_processed++;
		}
		elem = next;
	}
	elem = gdr_bounds_dirty_list.first();
	while (elem != nullptr) {
		bounds_walked++;
		SelfList<GeometryInstanceForwardClustered> *next = elem->next();
		GeometryInstanceForwardClustered *inst = elem->self();
		if (inst->gdr_render_list_cache_epoch != cache.epoch ||
				!inst->gdr_bounds_dirty ||
				!gdr_spatial_bounds_tracking) {
			elem->remove_from_list();
		} else {
			inst->gdr_bounds_dirty = false;
			_gdr_queue_bounds_dirty(inst);
			elem->remove_from_list();
			bounds_processed++;
		}
		elem = next;
	}
	gdr_render_list_event_lock.unlock();
	GDR::record_gdr_cached_event_counts(transform_walked, transform_processed, bounds_walked, bounds_processed, uint32_t(gdr_dirty_instance_ids.size()), uint32_t(gdr_dirty_bounds_upload.size()));
	_gdr_refresh_cached_render_list_alpha_depths(p_scene_data);
	if (p_track_animation_lod) {
		_gdr_refresh_cached_render_list_animation_lod(p_scene_data);
	}
}

/**
 * Attempts to reuse the cached opaque render-list layout for this frame.
 *
 * Purpose: Skips the full instance/surface fill scan and the opaque/motion
 * sorts when GPU LOD makes camera-dependent LOD/depth ordering irrelevant and
 * no layout-affecting input changed. On success refreshes alpha-owner depths,
 * pending transform rollovers/bounds, animation-LOD visibility/levels from
 * cached thresholds and restores the cached alpha traversal order before the
 * caller sorts alpha. Falls back cleanly (false) on any mismatch so the exact
 * full fill runs.
 * Parameters: p_render_data - current render data; p_pass_mode - fill pass
 * mode; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - fill parameters.
 * Returns: true when the cached layout was reused; false to run the full fill.
 * Side effects: On success updates alpha-owner depths, processes pending
 * rollover/bounds events, touches skeleton animation-LOD snapshots, restores
 * alpha traversal order and adds cached visible primitives to render_info.
 * Thread safety: Render-thread only.
 * Performance: O(instances) pointer compare + O(alpha elements + pending
 * events + animation-LOD instances * lod cap) + alpha-order copy; no surface
 * scan.
 * Limitations: Requires an exact cache match and GPU LOD active on opaque.
 */
bool RenderForwardClustered::_gdr_try_reuse_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass) {
#ifndef REAL_T_IS_DOUBLE
	if (!_gdr_validate_cached_render_list_fill(p_render_data, p_pass_mode, p_using_sdfgi, p_using_opaque_gi, p_using_motion_pass)) {
		return false;
	}
	GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	const RenderSceneDataRD *scene_data = p_render_data->scene_data;
	const bool track_animation_lod = GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) && GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD);
	const uint64_t frame = RSG::rasterizer->get_frame_number();
	if (p_render_data->render_info) {
		p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += int(cache.visible_primitives_delta);
	}
	_gdr_refresh_cached_render_list_frame(scene_data, track_animation_lod, frame);
	{
		GodotProfileZone("GDR restore cached alpha order");
		render_list[RENDER_LIST_ALPHA].elements = cache.alpha_traversal_order;
	}
	return true;
#else
	return false;
#endif
}

/**
 * Builds or invalidates the persistent opaque render-list layout cache.
 *
 * Purpose: Snapshots the eligible opaque fill layout after a full fill so
 * subsequent frames can skip the instance/surface scan and opaque/motion sorts
 * until a generation, parameter or instance change invalidates it. Captures
 * per-instance LOD thresholds, compact per-skeleton animation-LOD parts, the
 * compact validation pointer order, entries needing ephemeral per-frame
 * validation, the alpha traversal order (before sorting), the visible
 * primitive delta and build-time parameters.
 * Parameters: p_render_data - current render data; p_pass_mode - full-fill
 * pass mode; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - full-fill
 * parameters; p_visible_primitives_delta - visible primitives the full fill
 * added to render_info; p_track_animation_lod - whether animation-LOD
 * publishing ran this fill.
 * Returns: true when a reusable cache was built; false when invalidated.
 * Side effects: Rewrites or clears gdr_persistent_render_list_layout and
 * stamps the membership epoch on cached instances.
 * Thread safety: Render-thread only.
 * Performance: O(instances * lod cap + surfaces) only on cache-build frames.
 * Limitations: Rejects orthographic cameras, GI/lightmap configurations,
 * non-mesh instances, fade and lightmap/voxel-GI instances; layouts where GPU
 * LOD is not ready/active are rejected at build or reuse.
 */
bool RenderForwardClustered::_gdr_try_cache_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass, uint64_t p_visible_primitives_delta, bool p_track_animation_lod) {
	if (!_gdr_render_list_cache_stage_ready() || p_pass_mode != PASS_MODE_COLOR || p_using_sdfgi || p_using_opaque_gi ||
			p_render_data == nullptr || p_render_data->scene_data == nullptr || p_render_data->instances == nullptr ||
			p_render_data->scene_data->cam_orthogonal || !gdr_render_list_gpu_lod_active[RENDER_LIST_OPAQUE]) {
		_gdr_invalidate_render_list_cache();
		return false;
	}
	GdrPersistentRenderListLayout &cache = gdr_persistent_render_list_layout;
	cache.valid = false;
	cache.instances.clear();
	cache.animation_lod_groups.clear();
	cache.animation_lod_part_instances.clear();
	cache.animation_lod_part_lods.clear();
	cache.validation_instances.clear();
	cache.ephemeral_dynamic_indices.clear();
	cache.alpha_traversal_order.clear();
	const int instance_count = (int)p_render_data->instances->size();
	cache.instances.resize(instance_count);
	cache.validation_instances.resize(instance_count);
	cache.epoch = ++gdr_render_list_cache_epoch_counter;
	if (cache.epoch == 0) {
		cache.epoch = ++gdr_render_list_cache_epoch_counter;
	}
	HashMap<RID, uint32_t> animation_lod_group_map;
	const uint64_t frame = RSG::rasterizer->get_frame_number();
	for (int i = 0; i < instance_count; i++) {
		GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>((*p_render_data->instances)[i]);
		GdrRenderListInstanceEntry &entry = cache.instances[i];
		if (!_gdr_build_cached_render_list_instance(inst, entry)) {
			_gdr_invalidate_render_list_cache();
			return false;
		}
		entry.mirror = inst->mirror;
		entry.is_dynamic = _gdr_cached_instance_is_dynamic(inst, frame);
		if (inst->gdr_opaque_flags_cache != _gdr_cached_instance_expected_flags(inst, p_using_motion_pass, entry.is_dynamic)) {
			_gdr_invalidate_render_list_cache();
			return false;
		}
		cache.validation_instances[i] = inst;
		inst->gdr_render_list_cache_epoch = cache.epoch;
		if (!_gdr_cached_instance_has_permanent_dynamic_source(inst)) {
			cache.ephemeral_dynamic_indices.push_back(uint32_t(i));
		}
		if (inst->gdr_skeleton_rid.is_valid() && entry.has_surfaces) {
			uint32_t group_index = 0;
			HashMap<RID, uint32_t>::Iterator group_it = animation_lod_group_map.find(inst->gdr_skeleton_rid);
			if (group_it) {
				group_index = group_it->value;
			} else {
				group_index = cache.animation_lod_groups.size();
				GdrRenderListAnimationLodGroup group;
				group.skeleton_rid = inst->gdr_skeleton_rid;
				group.first_part = cache.animation_lod_part_instances.size();
				group.part_count = 0;
				cache.animation_lod_groups.push_back(group);
				animation_lod_group_map.insert(inst->gdr_skeleton_rid, group_index);
			}
			GdrRenderListAnimationLodLod lod;
			lod.lod_level_cap = entry.lod_level_cap;
			for (uint32_t k = 0; k < entry.lod_level_cap && k < GDR_RENDER_LIST_MAX_LOD_LEVELS; k++) {
				lod.lod_required_edge[k] = entry.lod_required_edge[k];
			}
			cache.animation_lod_part_instances.push_back(inst);
			cache.animation_lod_part_lods.push_back(lod);
			cache.animation_lod_groups[group_index].part_count++;
		}
	}
	cache.alpha_traversal_order = render_list[RENDER_LIST_ALPHA].elements;
	cache.layout_generation = gdr_layout_generation;
	cache.state_generation = gdr_render_state_generation;
	cache.input_generation = gdr_list_input_generation;
	cache.lod_distance_multiplier = p_render_data->scene_data->lod_distance_multiplier;
	cache.screen_mesh_lod_threshold = p_render_data->scene_data->screen_mesh_lod_threshold;
	cache.visible_primitives_delta = p_visible_primitives_delta;
	cache.using_motion_pass = p_using_motion_pass;
	cache.track_animation_lod = p_track_animation_lod;
	cache.valid = true;
	return true;
}

void RenderForwardClustered::_fill_render_list(RenderListType p_render_list, const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass, bool p_append) {
	GodotProfileZone("RenderForwardClustered::_fill_render_list");
	RuntimeProfileZone(RuntimeProfiler::SUB_RENDERING_FILL_RENDER_LIST);
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint64_t frame = RSG::rasterizer->get_frame_number();
	int64_t gdr_visible_primitives_before = 0;
	if (p_render_list == RENDER_LIST_OPAQUE && p_pass_mode == PASS_MODE_COLOR && !p_append && p_render_data->render_info != nullptr) {
		gdr_visible_primitives_before = p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME];
	}

	uint32_t lightmap_captures_used = 0;

	Plane near_plane = Plane(-p_render_data->scene_data->cam_transform.basis.get_column(Vector3::AXIS_Z), p_render_data->scene_data->cam_transform.origin);
	near_plane.d += p_render_data->scene_data->cam_projection.get_z_near();
	float z_max = p_render_data->scene_data->cam_projection.get_z_far() - p_render_data->scene_data->cam_projection.get_z_near();

	RenderList *rl = &render_list[p_render_list];
	gdr_scene_camera_orthogonal = p_render_data->scene_data->cam_orthogonal;
	const bool gdr_track_lod_layout = p_render_list != RENDER_LIST_SECONDARY && _gdr_gpu_lod_ready();
	const bool gdr_track_animation_lod = p_render_list == RENDER_LIST_OPAQUE && p_pass_mode == PASS_MODE_COLOR && !p_append &&
			GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) && GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD);
	Vector<Plane> gdr_animation_lod_planes;
	bool gdr_animation_lod_frustum_valid = false;
	if (gdr_track_animation_lod) {
		mesh_storage->skeleton_animation_lod_begin_publish();
		// GPU culling keeps out-of-frustum geometry instances in the CPU list.
		// Classify skinned visibility against the main camera plane set locally
		// so off-screen skeletons can be throttled without GPU readbacks.
		gdr_animation_lod_planes = p_render_data->scene_data->cam_projection.get_projection_planes(p_render_data->scene_data->cam_transform);
		gdr_animation_lod_frustum_valid = gdr_animation_lod_planes.size() == 6;
	}
	if (p_render_list == RENDER_LIST_OPAQUE && !p_append) {
		gdr_dirty_bounds_upload.clear();
		// GPU spatial bounds tracking for the next frame's dirty-instance
		// update is enabled while GPU culling is active on the opaque layout.
		// Capture the previous frame's stability before it is reset below.
		gdr_spatial_bounds_tracking = _gdr_spatial_stage_ready() && gdr_gpu_culling_scene_active;
		if (gdr_spatial_bounds_tracking && !gdr_spatial_bounds_prev_tracking) {
			// Seed the GPU local-AABB mirror when tracking turns on.
			_gdr_queue_all_bounds_dirty();
		}
		gdr_spatial_bounds_prev_tracking = gdr_spatial_bounds_tracking;
		// Publish last frame's readiness for Skeleton3D GPU animation before
		// resetting the per-frame scene-active flag below. Shadow passes keep
		// exact CPU animation because shadow culling uses CPU bounds.
		const bool ready_spatial = _gdr_spatial_stage_ready();
		const bool ready_scene = gdr_gpu_culling_scene_active;
		const uint32_t ready_shadows = p_render_data->render_shadow_count;
		gdr_shadow_pass_present = ready_shadows > 0u;
		GDR::record_gpu_animation_ready_inputs(ready_spatial, ready_scene, ready_shadows);
		// GPU animation may stay active with shadow passes: shadow caster culling
		// consumes the GPU skinned world AABBs mirrored back by
		// _gdr_readback_shadow_bounds() instead of the stale CPU bounds. Without
		// the spatial/culling prerequisites the exact CPU path still applies.
		GDR::set_gpu_animation_ready(GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION) && ready_spatial &&
				ready_scene);
		// Recomputed by _gdr_build_element_descriptors once the layout is
		// known; reset so an empty opaque list cannot keep the guard open.
		gdr_gpu_culling_scene_active = false;
		// Bins are only valid if the upcoming descriptor build repopulates them.
		_gdr_reset_opaque_bins();
	}
	_update_dirty_geometry_instances();

	// Vertex arrays and the shared skeleton atlas uniform set can be
	// freed/recreated without an instance or layout change (for example when a
	// skinning pool grows or the skeleton atlas reallocates for a newly
	// streamed instance). Fold both global generations into GDR's layout and
	// draw-state generations so persistent command streams never replay freed
	// RIDs.
	const uint64_t mesh_cache_generation = mesh_storage->mesh_surface_cache_generation_global();
	const uint64_t atlas_generation = mesh_storage->get_skeleton_atlas_buffer_generation();
	if (mesh_cache_generation != gdr_last_mesh_cache_generation || atlas_generation != gdr_last_skeleton_atlas_buffer_generation) {
		gdr_last_mesh_cache_generation = mesh_cache_generation;
		gdr_last_skeleton_atlas_buffer_generation = atlas_generation;
		gdr_render_state_generation++;
		gdr_layout_generation++;
	}

	// Persistent opaque render-list layout fast path: when GPU LOD makes the
	// camera-dependent LOD/depth ordering irrelevant and no layout input
	// changed, reuse last frame's opaque/motion element lists and skip the
	// per-instance/per-surface scan (alpha is restored and re-sorted by the
	// caller using refreshed depths). Falls back to the exact full fill below.
	if (p_render_list == RENDER_LIST_OPAQUE && !p_append && p_pass_mode == PASS_MODE_COLOR) {
		gdr_render_list_opaque_reused = _gdr_try_reuse_render_list_fill(p_render_data, p_pass_mode, p_using_sdfgi, p_using_opaque_gi, p_using_motion_pass);
		if (gdr_render_list_opaque_reused) {
			if (gdr_track_animation_lod) {
				mesh_storage->skeleton_animation_lod_end_publish();
			}
			return;
		}
	} else if (p_render_list == RENDER_LIST_OPAQUE) {
		gdr_render_list_opaque_reused = false;
	}

	if (p_render_list == RENDER_LIST_OPAQUE) {
		scene_state.used_sss = false;
		scene_state.used_screen_texture = false;
		scene_state.used_normal_texture = false;
		scene_state.used_depth_texture = false;
		scene_state.used_lightmap = false;
		scene_state.used_opaque_stencil = false;
	}
	if (!p_append) {
		rl->clear();
		if (p_render_list == RENDER_LIST_OPAQUE) {
			// Opaque fills motion and alpha lists.
			render_list[RENDER_LIST_MOTION].clear();
			render_list[RENDER_LIST_ALPHA].clear();
		}
	}

	//fill list

	const int instance_count = (int)p_render_data->instances->size();
	for (int i = 0; i < instance_count; i++) {
		// The instance and surface caches are separate allocations; stages
		// further ahead hide their cache misses while keeping iteration order
		// and list output identical to the original loop.
		if (i + 2 < instance_count) {
			const GeometryInstanceForwardClustered *prefetch_inst = static_cast<const GeometryInstanceForwardClustered *>((*p_render_data->instances)[i + 2]);
			GODDEM_PREFETCH_T0(prefetch_inst);
			GODDEM_PREFETCH_T0(&prefetch_inst->transform);
			GODDEM_PREFETCH_T0(&prefetch_inst->transformed_aabb);
			GODDEM_PREFETCH_T0(&prefetch_inst->surface_caches);
		}
		if (i + 1 < instance_count) {
			const GeometryInstanceForwardClustered *prefetch_inst = static_cast<const GeometryInstanceForwardClustered *>((*p_render_data->instances)[i + 1]);
			const GeometryInstanceSurfaceDataCache *prefetch_surf = prefetch_inst->surface_caches;
			if (prefetch_surf != nullptr) {
				GODDEM_PREFETCH_T0(prefetch_surf);
				GODDEM_PREFETCH_T0(&prefetch_surf->gdr_desc_flags);
				GODDEM_PREFETCH_T0(&prefetch_surf->next);
				if (prefetch_surf->surface != nullptr) {
					GODDEM_PREFETCH_T0(prefetch_surf->surface);
				}
			}
		}
		GeometryInstanceForwardClustered *inst = static_cast<GeometryInstanceForwardClustered *>((*p_render_data->instances)[i]);
		// Atlas resizes free the shared skeleton uniform set. Refresh each
		// skeleton instance on the first render list after the buffer changes so
		// neither direct nor GDR cached draws bind the freed RID.
	// Cache the skeleton validity/RID in the instance itself. The base
	// Data allocation lives on a separate heap cache line and was previously
	// chased for every one of the 102K mesh parts every frame.
	if (inst->gdr_skeleton_rid.is_valid()) {
			if (inst->skeleton_uniform_set_generation != atlas_generation) {
				inst->transforms_uniform_set = mesh_storage->skeleton_get_3d_uniform_set(inst->gdr_skeleton_rid, scene_shader.default_shader_rd, TRANSFORMS_UNIFORM_SET);
				inst->skeleton_uniform_set_generation = atlas_generation;
			}
		}
		if (p_render_list == RENDER_LIST_OPAQUE && gdr_spatial_bounds_tracking && inst->gdr_bounds_dirty) {
			// Queue local-AABB changes recorded during dirty-instance updates
			// for the compact GPU spatial bounds upload.
			inst->gdr_bounds_dirty = false;
			_gdr_queue_bounds_dirty(inst);
			_gdr_remove_pending_bounds_event(inst);
		}

		Vector3 center = inst->transform.origin;
		if (p_render_data->scene_data->cam_orthogonal) {
			if (inst->use_aabb_center) {
				center = inst->transformed_aabb.get_support(-near_plane.normal);
			}
			inst->depth = near_plane.distance_to(center) - inst->sorting_offset;
		} else {
			if (inst->use_aabb_center) {
				center = inst->transformed_aabb.position + (inst->transformed_aabb.size * 0.5);
			}
			inst->depth = p_render_data->scene_data->cam_transform.origin.distance_to(center) - inst->sorting_offset;
		}
		uint32_t depth_layer = CLAMP(int(inst->depth * 16 / z_max), 0, 15);

		uint32_t flags = inst->base_flags; //fill flags if appropriate

		if (inst->non_uniform_scale) {
			flags |= INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE;
		}
		bool uses_lightmap = false;
		bool uses_lightmap_specular = false;
		bool uses_gi = false;
		bool uses_motion = false;
		float fade_alpha = 1.0;

		if (inst->fade_near || inst->fade_far) {
			float fade_dist = inst->transformed_aabb.get_center().distance_to(p_render_data->scene_data->cam_transform.origin);
			// Use `smoothstep()` to make opacity changes more gradual and less noticeable to the player.
			if (inst->fade_far && fade_dist > inst->fade_far_begin) {
				fade_alpha = Math::smoothstep(0.0f, 1.0f, 1.0f - (fade_dist - inst->fade_far_begin) / (inst->fade_far_end - inst->fade_far_begin));
			} else if (inst->fade_near && fade_dist < inst->fade_near_end) {
				fade_alpha = Math::smoothstep(0.0f, 1.0f, (fade_dist - inst->fade_near_begin) / (inst->fade_near_end - inst->fade_near_begin));
			}
		}

		fade_alpha *= inst->force_alpha * inst->parent_fade_alpha;

		flags = (flags & ~INSTANCE_DATA_FLAGS_FADE_MASK) | (uint32_t(fade_alpha * 255.0) << INSTANCE_DATA_FLAGS_FADE_SHIFT);

		if (p_render_list == RENDER_LIST_OPAQUE) {
			// Setup GI
			if (inst->lightmap_instance.is_valid()) {
				// find index of the lightmap_instance of the instance being rendered
				int32_t lightmap_cull_index = -1;
				for (uint32_t j = 0; j < scene_state.lightmaps_used; j++) {
					if (scene_state.lightmap_ids[j] == inst->lightmap_instance) {
						lightmap_cull_index = j;
						break;
					}
				}
				if (lightmap_cull_index >= 0) {
					inst->gi_offset_cache = inst->lightmap_slice_index << 16;
					inst->gi_offset_cache |= lightmap_cull_index;
					flags |= INSTANCE_DATA_FLAG_USE_LIGHTMAP;
					if (scene_state.lightmap_has_sh[lightmap_cull_index]) {
						flags |= INSTANCE_DATA_FLAG_USE_SH_LIGHTMAP;
						uses_lightmap_specular = scene_state.lightmap_has_specular[lightmap_cull_index];
					}
					uses_lightmap = true;
				} else {
					inst->gi_offset_cache = 0xFFFFFFFF;
				}

			} else if (inst->lightmap_sh) {
				if (lightmap_captures_used < scene_state.max_lightmap_captures) {
					const Color *src_capture = inst->lightmap_sh->sh;
					LightmapCaptureData &lcd = scene_state.lightmap_captures[lightmap_captures_used];
					for (int j = 0; j < 9; j++) {
						lcd.sh[j * 4 + 0] = src_capture[j].r;
						lcd.sh[j * 4 + 1] = src_capture[j].g;
						lcd.sh[j * 4 + 2] = src_capture[j].b;
						lcd.sh[j * 4 + 3] = src_capture[j].a;
					}
					flags |= INSTANCE_DATA_FLAG_USE_LIGHTMAP_CAPTURE;
					inst->gi_offset_cache = lightmap_captures_used;
					lightmap_captures_used++;
					uses_lightmap = true;
				}

			} else {
				if (p_using_opaque_gi) {
					flags |= INSTANCE_DATA_FLAG_USE_GI_BUFFERS;
				}

				if (inst->voxel_gi_instances[0].is_valid()) {
					uint32_t probe0_index = 0xFFFF;
					uint32_t probe1_index = 0xFFFF;

					for (uint32_t j = 0; j < scene_state.voxelgis_used; j++) {
						if (scene_state.voxelgi_ids[j] == inst->voxel_gi_instances[0]) {
							probe0_index = j;
						} else if (scene_state.voxelgi_ids[j] == inst->voxel_gi_instances[1]) {
							probe1_index = j;
						}
					}

					if (probe0_index == 0xFFFF && probe1_index != 0xFFFF) {
						//0 must always exist if a probe exists
						SWAP(probe0_index, probe1_index);
					}

					inst->gi_offset_cache = probe0_index | (probe1_index << 16);
					flags |= INSTANCE_DATA_FLAG_USE_VOXEL_GI;
					uses_gi = true;
				} else {
					if (p_using_sdfgi && inst->can_sdfgi) {
						flags |= INSTANCE_DATA_FLAG_USE_SDFGI;
						uses_gi = true;
					}
					inst->gi_offset_cache = 0xFFFFFFFF;
				}
			}
			if (p_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS || p_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI || p_pass_mode == PASS_MODE_COLOR) {
				bool transform_changed = inst->transform_status == GeometryInstanceForwardClustered::TransformStatus::MOVED;
				bool has_mesh_instance = inst->mesh_instance.is_valid();
				bool has_skeleton = inst->gdr_skeleton_rid.is_valid();
				const bool recently_transformed = inst->prev_transform_change_frame != 0xFFFFFFFFULL &&
						frame >= inst->prev_transform_change_frame &&
						frame - inst->prev_transform_change_frame < 60;
				bool uses_particles = inst->base_flags & INSTANCE_DATA_FLAG_PARTICLES;
				bool is_multimesh_with_motion = !uses_particles && (inst->base_flags & INSTANCE_DATA_FLAG_MULTIMESH) && mesh_storage->_multimesh_uses_motion_vectors_offsets(inst->data->base);
				// Skeleton-bound and recently transformed instances (including
				// BoneAttachment props driven in lockstep with throttled skeletons)
				// stay dynamic regardless of transient transform-status bookkeeping.
				// Keeping this stable prevents staggered animation updates from
				// flipping descriptor flags and invalidating GPU-LOD layout caches /
				// GPU-animation readiness.
				const bool has_gdr_attachment = inst->gdr_attachment_enabled;
		bool is_dynamic = transform_changed || has_mesh_instance || has_skeleton || has_gdr_attachment || recently_transformed || uses_particles || is_multimesh_with_motion;
				if (p_pass_mode == PASS_MODE_COLOR && p_using_motion_pass) {
					uses_motion = is_dynamic;
				} else if (is_dynamic) {
					flags |= INSTANCE_DATA_FLAGS_DYNAMIC;
				}
			}
		}
		inst->flags_cache = flags;
		if (p_render_list == RENDER_LIST_OPAQUE && p_pass_mode == PASS_MODE_COLOR) {
			inst->gdr_opaque_flags_cache = flags;
		}

		GeometryInstanceSurfaceDataCache *surf = inst->surface_caches;
		uint32_t gdr_instance_animation_lod = UINT32_MAX;

		float lod_distance = 0.0;

		if (p_render_data->scene_data->cam_orthogonal) {
			lod_distance = 1.0;
		} else {
			Vector3 aabb_min = inst->transformed_aabb.position;
			Vector3 aabb_max = inst->transformed_aabb.position + inst->transformed_aabb.size;
			Vector3 camera_position = p_render_data->scene_data->main_cam_transform.origin;
			Vector3 surface_distance = Vector3(0.0, 0.0, 0.0).max(aabb_min - camera_position).max(camera_position - aabb_max);

			lod_distance = surface_distance.length();
		}

		if (unlikely(inst->transform_status != GeometryInstanceForwardClustered::TransformStatus::NONE && frame > inst->prev_transform_change_frame && inst->prev_transform_change_frame)) {
			inst->prev_transform = inst->transform;
			inst->transform_status = GeometryInstanceForwardClustered::TransformStatus::NONE;
			_gdr_remove_pending_transform_event(inst);
			if (inst->gdr_instance_id != UINT32_MAX) {
				_gdr_mark_instance_dirty(inst);
			}
		}

		// Cache per-instance descriptor fields on each surface so the GPU prep
		// descriptor pass only touches the surface cache line, not the owner.
		const uint32_t gdr_desc_flags = inst->flags_cache;
		const uint32_t gdr_desc_gi_offset = inst->gi_offset_cache;
		const bool gdr_desc_cant_repeat = (gdr_desc_flags & INSTANCE_DATA_FLAG_MULTIMESH) || inst->mesh_instance.is_valid();
		const bool gdr_desc_mirror = inst->mirror;
		const uint32_t gdr_desc_owner_flags_base =
				(inst->mirror ? 1u : 0u) |
				(inst->base_flags & (INSTANCE_DATA_FLAG_MULTIMESH | INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D | INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR | INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA | INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT | INSTANCE_DATA_FLAG_PARTICLES));
		const bool gdr_desc_instance_empty = inst->instance_count == 0;
		const bool gdr_desc_instance_single = inst->instance_count <= 1;
		const RID gdr_desc_xforms_uniform_set = inst->transforms_uniform_set;

		while (surf) {
			const uint32_t new_owner_flags = gdr_desc_owner_flags_base | ((surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS) ? (1u << 16) : 0u);
			bool layout_changed = false;
			uint32_t old_uses_flags = 0;
			uint32_t old_color_mask = 0;
			uint64_t old_key1_masked = 0;
			uint64_t old_key2 = 0;
			if (gdr_track_lod_layout) {
				layout_changed = !surf->gdr_opaque_layout_valid ||
						surf->gdr_desc_flags != gdr_desc_flags ||
						surf->gdr_desc_gi_offset != gdr_desc_gi_offset ||
						surf->gdr_desc_cant_repeat != gdr_desc_cant_repeat ||
						surf->gdr_desc_mirror != gdr_desc_mirror ||
						surf->gdr_desc_owner_flags != new_owner_flags ||
						surf->gdr_desc_xforms_uniform_set != gdr_desc_xforms_uniform_set ||
						surf->gdr_desc_instance_empty != gdr_desc_instance_empty ||
						surf->gdr_desc_instance_single != gdr_desc_instance_single;
				// Compare against the last opaque fill, not against the live
				// surf->sort/color_pass_inclusion_mask which a shadow pass may
				// have overwritten earlier in the same frame.
				old_uses_flags = surf->gdr_opaque_layout_uses_flags;
				old_color_mask = surf->gdr_opaque_layout_color_mask;
				old_key1_masked = surf->gdr_opaque_layout_key1_masked;
				old_key2 = surf->gdr_opaque_layout_key2;
			}
			// Cache descriptor fields only for the primary opaque fill. A shadow
			// (secondary) pass fills the same surfaces with different transient
			// flags/gi_offset values; writing them here made the next opaque fill
			// see layout_changed on every shadow caster every frame and bump
			// gdr_layout_generation/render_state_generation, invalidating the GDR
			// render-list cache whenever any shadow caster exists.
			if (p_render_list != RENDER_LIST_SECONDARY) {
				surf->gdr_desc_flags = gdr_desc_flags;
				surf->gdr_desc_gi_offset = gdr_desc_gi_offset;
				surf->gdr_desc_cant_repeat = gdr_desc_cant_repeat;
				surf->gdr_desc_mirror = gdr_desc_mirror;
				surf->gdr_desc_owner_flags = new_owner_flags;
				surf->gdr_desc_xforms_uniform_set = gdr_desc_xforms_uniform_set;
				surf->gdr_desc_instance_empty = gdr_desc_instance_empty;
				surf->gdr_desc_instance_single = gdr_desc_instance_single;
			}
			surf->sort.uses_forward_gi = 0;
			surf->sort.uses_lightmap = 0;
			surf->uses_lightmap_specular = false;

			// LOD
			if (p_render_data->scene_data->screen_mesh_lod_threshold > 0.0 && mesh_storage->mesh_surface_has_lod(surf->surface)) {
				uint32_t indices = 0;
				surf->sort.lod_index = mesh_storage->mesh_surface_get_lod(surf->surface, inst->lod_model_scale * inst->lod_bias, lod_distance * p_render_data->scene_data->lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, indices);
				if (p_render_data->render_info) {
					indices = _indices_to_primitives(surf->primitive, indices);
					if (p_render_list == RENDER_LIST_OPAQUE) { //opaque
						p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
					} else if (p_render_list == RENDER_LIST_SECONDARY) { //shadow
						p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
					}
				}
			} else {
				surf->sort.lod_index = 0;
				if (p_render_data->render_info) {
					// This does not include primitives rendered via indirect draw calls.
					uint32_t to_draw = mesh_storage->mesh_surface_get_vertices_drawn_count(surf->surface);
					to_draw = _indices_to_primitives(surf->primitive, to_draw);
					to_draw *= inst->instance_count;
					if (p_render_list == RENDER_LIST_OPAQUE) { //opaque
						p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += to_draw;
					} else if (p_render_list == RENDER_LIST_SECONDARY) { //shadow
						p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += to_draw;
					}
				}
			}

			if (gdr_track_animation_lod && inst->gdr_skeleton_rid.is_valid()) {
				gdr_instance_animation_lod = MIN(gdr_instance_animation_lod, uint32_t(surf->sort.lod_index));
			}

			// ADD Element
			if (p_pass_mode == PASS_MODE_COLOR) {
#ifdef DEBUG_ENABLED
				bool force_alpha = unlikely(get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW);
#else
				bool force_alpha = false;
#endif

				if (fade_alpha < FADE_ALPHA_PASS_THRESHOLD) {
					force_alpha = true;
				}

				if (!force_alpha && (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH | GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE))) {
					rl->add_element(surf);
				}

				if (force_alpha || (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
					surf->color_pass_inclusion_mask = COLOR_PASS_FLAG_TRANSPARENT;
					render_list[RENDER_LIST_ALPHA].add_element(surf);
					if (uses_gi) {
						surf->sort.uses_forward_gi = 1;
					}
				} else if (p_using_motion_pass && (uses_motion || (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_MOTION_VECTOR))) {
					surf->color_pass_inclusion_mask = COLOR_PASS_FLAG_MOTION_VECTORS;
					render_list[RENDER_LIST_MOTION].add_element(surf);
				} else {
					surf->color_pass_inclusion_mask = 0;
				}

				if (uses_lightmap) {
					surf->sort.uses_lightmap = 1;
					surf->uses_lightmap_specular = uses_lightmap_specular;
					scene_state.used_lightmap = true;
				}

				if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_SUBSURFACE_SCATTERING) {
					scene_state.used_sss = true;
				}
				if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_SCREEN_TEXTURE) {
					scene_state.used_screen_texture = true;
				}
				if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_NORMAL_TEXTURE) {
					scene_state.used_normal_texture = true;
				}
				if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DEPTH_TEXTURE) {
					scene_state.used_depth_texture = true;
				}
				if ((surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_STENCIL) && !force_alpha && (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH | GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE))) {
					scene_state.used_opaque_stencil = true;
				}
			} else if (p_pass_mode == PASS_MODE_SHADOW || p_pass_mode == PASS_MODE_SHADOW_DP) {
				if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW) {
					rl->add_element(surf);
				}
			} else if (p_pass_mode == PASS_MODE_DEPTH_MATERIAL) {
				if (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH | GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE | GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
					rl->add_element(surf);
				}
			} else {
				if (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH | GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE)) {
					rl->add_element(surf);
				}
			}

			surf->sort.depth_layer = depth_layer;

			// Track every layout-affecting field so a stable GPU-LOD list can
			// skip the per-element descriptor/hash build while unchanged.
			if (gdr_track_lod_layout) {
				const uint32_t new_uses_flags = uint32_t(surf->sort.uses_forward_gi) | (uint32_t(surf->sort.uses_lightmap) << 1) | (uint32_t(surf->uses_lightmap_specular ? 1u : 0u) << 2);
				const uint32_t new_color_mask = surf->color_pass_inclusion_mask;
				const uint64_t new_key1_masked = surf->sort.sort_key1 & ~uint64_t(0xF0FFu);
				const uint64_t new_key2 = surf->sort.sort_key2;
				const bool opaque_signature_changed = new_uses_flags != old_uses_flags ||
						new_color_mask != old_color_mask ||
						new_key1_masked != old_key1_masked ||
						new_key2 != old_key2;
				if (layout_changed || opaque_signature_changed) {
					gdr_layout_generation++;
					if (layout_changed) {
						// Changed surface descriptor fields (for example a new
						// skeleton atlas uniform set RID) must invalidate
						// persistent command streams even when the sort order is
						// unchanged.
						gdr_render_state_generation++;
					}
				}
				surf->gdr_opaque_layout_uses_flags = new_uses_flags;
				surf->gdr_opaque_layout_color_mask = new_color_mask;
				surf->gdr_opaque_layout_key1_masked = new_key1_masked;
				surf->gdr_opaque_layout_key2 = new_key2;
				surf->gdr_opaque_layout_valid = true;
			}

			surf = surf->next;
		}

		if (gdr_track_animation_lod && gdr_instance_animation_lod != UINT32_MAX && inst->gdr_skeleton_rid.is_valid()) {
			bool gdr_instance_anim_lod_visible = true;
			if (gdr_animation_lod_frustum_valid) {
				const AABB &aabb = inst->transformed_aabb;
				const Vector3 half_extents = aabb.size * 0.5f;
				const Vector3 center = aabb.position + half_extents;
				const Plane *planes = gdr_animation_lod_planes.ptr();
				for (uint32_t plane_index = 0; plane_index < 6; plane_index++) {
					const Plane &plane = planes[plane_index];
					const Vector3 test_point(
							center.x + (plane.normal.x > 0.0f ? -half_extents.x : half_extents.x),
							center.y + (plane.normal.y > 0.0f ? -half_extents.y : half_extents.y),
							center.z + (plane.normal.z > 0.0f ? -half_extents.z : half_extents.z));
					if (plane.is_point_over(test_point)) {
						gdr_instance_anim_lod_visible = false;
						break;
					}
				}
			}
			if (gdr_instance_anim_lod_visible) {
				mesh_storage->skeleton_animation_lod_touch(inst->gdr_skeleton_rid, gdr_instance_animation_lod);
			}
		}
	}

	if (p_render_list == RENDER_LIST_OPAQUE && lightmap_captures_used) {
		RD::get_singleton()->buffer_update(scene_state.lightmap_capture_buffer, 0, sizeof(LightmapCaptureData) * lightmap_captures_used, scene_state.lightmap_captures);
	}

	if (gdr_track_animation_lod) {
		mesh_storage->skeleton_animation_lod_end_publish();
	}

	// Snapshot this full opaque fill for the persistent render-list layout fast
	// path (before the caller sorts opaque/motion/alpha lists, so the cached
	// alpha traversal order matches the original fill input).
	if (p_render_list == RENDER_LIST_OPAQUE && !p_append && p_pass_mode == PASS_MODE_COLOR) {
		uint64_t visible_delta = 0;
		if (p_render_data->render_info != nullptr) {
			const int64_t visible_after = p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME];
			if (visible_after > gdr_visible_primitives_before) {
				visible_delta = uint64_t(visible_after - gdr_visible_primitives_before);
			}
		}
		_gdr_try_cache_render_list_fill(p_render_data, p_pass_mode, p_using_sdfgi, p_using_opaque_gi, p_using_motion_pass, visible_delta, gdr_track_animation_lod);
	}
}

void RenderForwardClustered::_setup_voxelgis(const PagedArray<RID> &p_voxelgis) {
	scene_state.voxelgis_used = MIN(p_voxelgis.size(), uint32_t(MAX_VOXEL_GI_INSTANCESS));
	for (uint32_t i = 0; i < scene_state.voxelgis_used; i++) {
		scene_state.voxelgi_ids[i] = p_voxelgis[i];
	}
}

void RenderForwardClustered::_setup_lightmaps(const RenderDataRD *p_render_data, const PagedArray<RID> &p_lightmaps, const Transform3D &p_cam_transform) {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	scene_state.lightmaps_used = 0;
	for (int i = 0; i < (int)p_lightmaps.size(); i++) {
		if (i >= (int)scene_state.max_lightmaps) {
			break;
		}

		RID lightmap = light_storage->lightmap_instance_get_lightmap(p_lightmaps[i]);

		// Transform (for directional lightmaps).
		Basis to_lm = light_storage->lightmap_instance_get_transform(p_lightmaps[i]).basis.inverse() * p_cam_transform.basis;
		to_lm = to_lm.inverse().transposed(); //will transform normals
		RendererRD::MaterialStorage::store_transform_3x3(to_lm, scene_state.lightmaps[i].normal_xform_and_specular_intensity);

		// Light texture size.
		Vector2i lightmap_size = light_storage->lightmap_get_light_texture_size(lightmap);
		scene_state.lightmaps[i].texture_size[0] = lightmap_size[0];
		scene_state.lightmaps[i].texture_size[1] = lightmap_size[1];

		// Exposure.
		scene_state.lightmaps[i].exposure_normalization = 1.0;
		scene_state.lightmaps[i].flags = light_storage->lightmap_get_shadowmask_mode(lightmap);
		if (p_render_data->camera_attributes.is_valid()) {
			float baked_exposure = light_storage->lightmap_get_baked_exposure_normalization(lightmap);
			float enf = RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
			scene_state.lightmaps[i].exposure_normalization = enf / baked_exposure;
		}

		scene_state.lightmap_ids[i] = p_lightmaps[i];
		scene_state.lightmap_has_sh[i] = light_storage->lightmap_uses_spherical_harmonics(lightmap);

		float &specular_intensity = scene_state.lightmaps[i].normal_xform_and_specular_intensity[3];
		specular_intensity = light_storage->lightmap_get_specular_intensity(lightmap);
		scene_state.lightmap_has_specular[i] = scene_state.lightmap_has_sh[i] && (specular_intensity > 0.0f);

		scene_state.lightmaps_used++;
	}
	if (scene_state.lightmaps_used > 0) {
		RD::get_singleton()->buffer_update(scene_state.lightmap_buffer, 0, sizeof(LightmapData) * scene_state.lightmaps_used, scene_state.lightmaps);
	}
}

/* SDFGI */

void RenderForwardClustered::_update_sdfgi(RenderDataRD *p_render_data) {
	if (p_render_data->sdfgi_update_data == nullptr) {
		return;
	}

	Ref<RenderSceneBuffersRD> rb;
	if (p_render_data && p_render_data->render_buffers.is_valid()) {
		rb = p_render_data->render_buffers;
	}

	if (rb.is_valid() && rb->has_custom_data(RB_SCOPE_SDFGI)) {
		RENDER_TIMESTAMP("Render SDFGI");
		Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
		float exposure_normalization = 1.0;

		if (p_render_data->camera_attributes.is_valid()) {
			exposure_normalization = RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
		}
		for (int i = 0; i < p_render_data->render_sdfgi_region_count; i++) {
			sdfgi->render_region(rb, p_render_data->render_sdfgi_regions[i].region, p_render_data->render_sdfgi_regions[i].instances, exposure_normalization);
		}
		if (p_render_data->sdfgi_update_data->update_static) {
			sdfgi->render_static_lights(p_render_data, rb, p_render_data->sdfgi_update_data->static_cascade_count, p_render_data->sdfgi_update_data->static_cascade_indices, p_render_data->sdfgi_update_data->static_positional_lights);
		}
	}
}

/* Debug */

void RenderForwardClustered::_debug_draw_cluster(Ref<RenderSceneBuffersRD> p_render_buffers) {
	if (p_render_buffers.is_valid() && current_cluster_builder != nullptr) {
		RSE::ViewportDebugDraw dd = get_debug_draw_mode();

		if (dd == RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_OMNI_LIGHTS || dd == RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_SPOT_LIGHTS || dd == RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_AREA_LIGHTS || dd == RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_DECALS || dd == RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_REFLECTION_PROBES) {
			ClusterBuilderRD::ElementType elem_type = ClusterBuilderRD::ELEMENT_TYPE_MAX;
			switch (dd) {
				case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_OMNI_LIGHTS:
					elem_type = ClusterBuilderRD::ELEMENT_TYPE_OMNI_LIGHT;
					break;
				case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_SPOT_LIGHTS:
					elem_type = ClusterBuilderRD::ELEMENT_TYPE_SPOT_LIGHT;
					break;
				case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_AREA_LIGHTS:
					elem_type = ClusterBuilderRD::ELEMENT_TYPE_AREA_LIGHT;
					break;
				case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_DECALS:
					elem_type = ClusterBuilderRD::ELEMENT_TYPE_DECAL;
					break;
				case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_REFLECTION_PROBES:
					elem_type = ClusterBuilderRD::ELEMENT_TYPE_REFLECTION_PROBE;
					break;
				default: {
				}
			}
			current_cluster_builder->debug(elem_type);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
// FOG SHADER

void RenderForwardClustered::_update_volumetric_fog(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const Projection &p_cam_projection, const Transform3D &p_cam_transform, const Transform3D &p_prev_cam_inv_transform, RID p_shadow_atlas, int p_directional_light_count, bool p_use_directional_shadows, int p_positional_light_count, int p_voxel_gi_count, const PagedArray<RID> &p_fog_volumes) {
	ERR_FAIL_COND(p_render_buffers.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	ERR_FAIL_COND(!p_render_buffers->has_custom_data(RB_SCOPE_GI));
	Ref<RendererRD::GI::RenderBuffersGI> rbgi = p_render_buffers->get_custom_data(RB_SCOPE_GI);

	Ref<RendererRD::GI::SDFGI> sdfgi;
	if (p_render_buffers->has_custom_data(RB_SCOPE_SDFGI)) {
		sdfgi = p_render_buffers->get_custom_data(RB_SCOPE_SDFGI);
	}

	Size2i size = p_render_buffers->get_internal_size();
	float ratio = float(size.x) / float((size.x + size.y) / 2);
	uint32_t target_width = uint32_t(float(get_volumetric_fog_size()) * ratio);
	uint32_t target_height = uint32_t(float(get_volumetric_fog_size()) / ratio);

	if (p_render_buffers->has_custom_data(RB_SCOPE_FOG)) {
		Ref<RendererRD::Fog::VolumetricFog> fog = p_render_buffers->get_custom_data(RB_SCOPE_FOG);
		//validate
		if (p_environment.is_null() || !environment_get_volumetric_fog_enabled(p_environment) || fog->width != target_width || fog->height != target_height || fog->depth != get_volumetric_fog_depth()) {
			p_render_buffers->set_custom_data(RB_SCOPE_FOG, Ref<RenderBufferCustomDataRD>());
		}
	}

	if (p_environment.is_null() || !environment_get_volumetric_fog_enabled(p_environment)) {
		//no reason to enable or update, bye
		return;
	}

	if (p_environment.is_valid() && environment_get_volumetric_fog_enabled(p_environment) && !p_render_buffers->has_custom_data(RB_SCOPE_FOG)) {
		//required volumetric fog but not existing, create
		Ref<RendererRD::Fog::VolumetricFog> fog;

		fog.instantiate();
		fog->init(Vector3i(target_width, target_height, get_volumetric_fog_depth()), sky.sky_shader.default_shader_rd);

		p_render_buffers->set_custom_data(RB_SCOPE_FOG, fog);
	}

	if (p_render_buffers->has_custom_data(RB_SCOPE_FOG)) {
		Ref<RendererRD::Fog::VolumetricFog> fog = p_render_buffers->get_custom_data(RB_SCOPE_FOG);

		RendererRD::Fog::VolumetricFogSettings settings;
		settings.rb_size = size;
		settings.time = time;
		settings.is_using_radiance_octmap_array = is_using_radiance_octmap_array();
		settings.max_cluster_elements = RendererRD::LightStorage::get_singleton()->get_max_cluster_elements();
		settings.volumetric_fog_filter_active = get_volumetric_fog_filter_active();

		settings.shadow_sampler = shadow_sampler;
		settings.shadow_atlas_depth = RendererRD::LightStorage::get_singleton()->owns_shadow_atlas(p_shadow_atlas) ? RendererRD::LightStorage::get_singleton()->shadow_atlas_get_texture(p_shadow_atlas) : RID();
		settings.voxel_gi_buffer = rbgi->get_voxel_gi_buffer();
		settings.omni_light_buffer = RendererRD::LightStorage::get_singleton()->get_omni_light_buffer();
		settings.spot_light_buffer = RendererRD::LightStorage::get_singleton()->get_spot_light_buffer();
		settings.area_light_buffer = RendererRD::LightStorage::get_singleton()->get_area_light_buffer();
		settings.area_light_atlas = RendererRD::TextureStorage::get_singleton()->area_light_atlas_get_texture();
		settings.directional_shadow_depth = RendererRD::LightStorage::get_singleton()->directional_shadow_get_texture();
		settings.directional_light_buffer = RendererRD::LightStorage::get_singleton()->get_directional_light_buffer();

		settings.vfog = fog;
		settings.cluster_builder = rb_data->cluster_builder;
		settings.rbgi = rbgi;
		settings.sdfgi = sdfgi;
		settings.env = p_environment;
		settings.sky = &sky;
		settings.gi = &gi;

		RendererRD::Fog::get_singleton()->volumetric_fog_update(settings, p_cam_projection, p_cam_transform, p_prev_cam_inv_transform, p_shadow_atlas, p_directional_light_count, p_use_directional_shadows, p_positional_light_count, p_voxel_gi_count, p_fog_volumes);
	}
}

/* Lighting */

void RenderForwardClustered::setup_added_reflection_probe(const Transform3D &p_transform, const Vector3 &p_half_size) {
	if (current_cluster_builder != nullptr) {
		current_cluster_builder->add_box(ClusterBuilderRD::BOX_TYPE_REFLECTION_PROBE, p_transform, p_half_size);
	}
}

void RenderForwardClustered::setup_added_light(const RSE::LightType p_type, const Transform3D &p_transform, float p_radius, float p_spot_aperture, const Vector2 &p_area_size) {
	if (current_cluster_builder != nullptr) {
		ClusterBuilderRD::LightType type;
		if (p_type == RSE::LIGHT_SPOT) {
			type = ClusterBuilderRD::LIGHT_TYPE_SPOT;
		} else if (p_type == RSE::LIGHT_OMNI) {
			type = ClusterBuilderRD::LIGHT_TYPE_OMNI;
		} else {
			type = ClusterBuilderRD::LIGHT_TYPE_AREA;
		}

		current_cluster_builder->add_light(type, p_transform, p_radius, p_spot_aperture, p_area_size);
	}
}

void RenderForwardClustered::setup_added_decal(const Transform3D &p_transform, const Vector3 &p_half_size) {
	if (current_cluster_builder != nullptr) {
		current_cluster_builder->add_box(ClusterBuilderRD::BOX_TYPE_DECAL, p_transform, p_half_size);
	}
}

/* Render scene */

void RenderForwardClustered::_process_ssao(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_buffers, const Projection *p_projections) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_render_buffers.is_null());
	ERR_FAIL_COND(p_environment.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	RENDER_TIMESTAMP("Process SSAO");

	RendererRD::SSEffects::SSAOSettings settings;
	settings.radius = environment_get_ssao_radius(p_environment);
	settings.intensity = environment_get_ssao_intensity(p_environment);
	settings.power = environment_get_ssao_power(p_environment);
	settings.detail = environment_get_ssao_detail(p_environment);
	settings.horizon = environment_get_ssao_horizon(p_environment);
	settings.sharpness = environment_get_ssao_sharpness(p_environment);
	settings.full_screen_size = p_render_buffers->get_internal_size();

	ss_effects->ssao_allocate_buffers(p_render_buffers, rb_data->ss_effects_data.ssao, settings);

	for (uint32_t v = 0; v < p_render_buffers->get_view_count(); v++) {
		ss_effects->generate_ssao(p_render_buffers, rb_data->ss_effects_data.ssao, v, p_normal_buffers[v], p_projections[v], settings);
	}
}

void RenderForwardClustered::_process_ssil(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_buffers, const Projection *p_projections, const Transform3D &p_transform) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_render_buffers.is_null());
	ERR_FAIL_COND(p_environment.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	RENDER_TIMESTAMP("Process SSIL");

	RendererRD::SSEffects::SSILSettings settings;
	settings.radius = environment_get_ssil_radius(p_environment);
	settings.intensity = environment_get_ssil_intensity(p_environment);
	settings.sharpness = environment_get_ssil_sharpness(p_environment);
	settings.normal_rejection = environment_get_ssil_normal_rejection(p_environment);
	settings.full_screen_size = p_render_buffers->get_internal_size();

	ss_effects->ssil_allocate_buffers(p_render_buffers, rb_data->ss_effects_data.ssil, settings);

	Transform3D transform = p_transform;
	transform.set_origin(Vector3(0.0, 0.0, 0.0));

	for (uint32_t v = 0; v < p_render_buffers->get_view_count(); v++) {
		Projection correction;
		correction.set_depth_correction(true);
		Projection projection = correction * p_projections[v];
		Projection last_frame_projection = rb_data->ss_effects_data.ssil_last_frame_projections[v] * Projection(rb_data->ss_effects_data.ssil_last_frame_transform.affine_inverse()) * Projection(transform) * projection.inverse();

		ss_effects->screen_space_indirect_lighting(p_render_buffers, rb_data->ss_effects_data.ssil, v, p_normal_buffers[v], p_projections[v], last_frame_projection, settings);

		rb_data->ss_effects_data.ssil_last_frame_projections[v] = projection;
	}
	rb_data->ss_effects_data.ssil_last_frame_transform = transform;
}

void RenderForwardClustered::_process_ssr(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_slices, const Projection *p_projections, const Vector3 *p_eye_offsets, const Transform3D &p_transform) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_render_buffers.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	RENDER_TIMESTAMP("Process SSR");

	ss_effects->ssr_allocate_buffers(p_render_buffers, rb_data->ss_effects_data.ssr, p_render_buffers->get_base_data_format());

	Projection reprojections[RendererSceneRender::MAX_RENDER_VIEWS];

	for (uint32_t v = 0; v < p_render_buffers->get_view_count(); v++) {
		Projection correction;
		correction.set_depth_correction(true);

		Projection projection = correction * p_projections[v];

		reprojections[v] = rb_data->ss_effects_data.ssr_last_frame_projections[v] * Projection(rb_data->ss_effects_data.ssr_last_frame_transform.affine_inverse()) * Projection(p_transform) * projection.inverse();

		rb_data->ss_effects_data.ssr_last_frame_projections[v] = projection;
	}
	rb_data->ss_effects_data.ssr_last_frame_transform = p_transform;

	ss_effects->screen_space_reflection(p_render_buffers, rb_data->ss_effects_data.ssr, p_normal_slices, environment_get_ssr_max_steps(p_environment), environment_get_ssr_fade_in(p_environment), environment_get_ssr_fade_out(p_environment), environment_get_ssr_depth_tolerance(p_environment), p_projections, reprojections, p_eye_offsets, *copy_effects);
}

void RenderForwardClustered::_process_sscs(Ref<RenderSceneBuffersRD> p_render_buffers, const Projection *p_projections, const Transform3D &p_transform, const LocalVector<int> &p_contact_shadows, const RenderShadowData *p_render_shadows, const float p_taa_frame_count) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_render_buffers.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	RENDER_TIMESTAMP("Process SSCS");

	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	RendererRD::SSEffects::SSCSSettings settings;
	settings.quality = RSE::ScreenSpaceContactShadowsLength(GLOBAL_GET_CACHED(int, "rendering/lights_and_shadows/contact_shadow/shadow_length"));
	settings.surface_thickness = GLOBAL_GET_CACHED(float, "rendering/lights_and_shadows/contact_shadow/surface_thickness");

	Transform3D inverse_transform = p_transform.affine_inverse();

	ss_effects->sscs_allocate_buffers(p_render_buffers, rb_data->ss_effects_data.sscs, p_contact_shadows.size());

	for (uint32_t i = 0; i < p_contact_shadows.size(); i++) {
		RID light_instance = p_render_shadows[p_contact_shadows[i]].light;
		RID base = light_storage->light_instance_get_base_light(light_instance);
		if (!light_storage->light_get_allow_contact_shadows(base)) {
			continue;
		}

		Transform3D light_transform = light_storage->light_instance_get_base_transform(light_instance);
		Vector3 light_direction = inverse_transform.basis.xform(light_transform.basis.xform(Vector3(0, 0, 1))).normalized();

		float blur = light_storage->light_get_param(base, RSE::LIGHT_PARAM_CONTACT_SHADOW_BLUR);

		ss_effects->screen_space_contact_shadows(p_render_buffers, rb_data->ss_effects_data.sscs, settings, p_projections, light_direction, i, blur, p_taa_frame_count);
	}
}

void RenderForwardClustered::_copy_framebuffer_to_ss_effects(Ref<RenderSceneBuffersRD> p_render_buffers, bool p_use_ssil, bool p_use_ssr) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_render_buffers.is_null());

	ss_effects->copy_internal_texture_to_last_frame(p_render_buffers, *copy_effects);
}

void RenderForwardClustered::_pre_opaque_render(RenderDataRD *p_render_data, bool p_use_ssao, bool p_use_ssil, bool p_use_ssr, bool p_use_sscs, bool p_use_gi, const RID *p_normal_roughness_slices, const RID *p_voxel_gi_buffer_slices) {
	// Render shadows while GI is rendering, due to how barriers are handled, this should happen at the same time
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	RendererRD::TextureStorage *texture_storage = RendererRD::TextureStorage::get_singleton();

	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	Ref<RenderBufferDataForwardClustered> rb_data;
	if (rb.is_valid() && rb->has_custom_data(RB_SCOPE_FORWARD_CLUSTERED)) {
		// Our forward clustered custom data buffer will only be available when we're rendering our normal view.
		// This will not be available when rendering reflection probes.
		rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	}

	RENDER_TIMESTAMP("Setup Shadows");

	if (rb.is_valid() && p_use_gi && rb->has_custom_data(RB_SCOPE_SDFGI)) {
		Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
		sdfgi->store_probes();
	}

	Size2i viewport_size = Size2i(1, 1);
	if (rb.is_valid()) {
		viewport_size = rb->get_internal_size();
	}

	p_render_data->cube_shadows.clear();
	p_render_data->shadows.clear();
	p_render_data->directional_shadows.clear();
	p_render_data->contact_shadows.clear();

	float lod_distance_multiplier = p_render_data->scene_data->cam_projection.get_lod_multiplier();
	{
		for (int i = 0; i < p_render_data->render_shadow_count; i++) {
			RID li = p_render_data->render_shadows[i].light;
			RID base = light_storage->light_instance_get_base_light(li);

			if (light_storage->light_get_type(base) == RSE::LIGHT_DIRECTIONAL) {
				p_render_data->directional_shadows.push_back(i);

				if (rb_data.is_valid() && ss_effects) {
					// Add contact shadows to be processed
					if (p_render_data->render_shadows[i].pass == 0 && light_storage->light_get_allow_contact_shadows(base)) {
						// Contact shadows only need one pass
						p_render_data->contact_shadows.push_back(i);
					}
				}

			} else if (light_storage->light_get_type(base) == RSE::LIGHT_OMNI && light_storage->light_omni_get_shadow_mode(base) == RSE::LIGHT_OMNI_SHADOW_CUBE) {
				p_render_data->cube_shadows.push_back(i);
			} else {
				p_render_data->shadows.push_back(i);
			}
		}

		if (p_render_data->cube_shadows.size()) {
			RENDER_TIMESTAMP("Render OmniLight Shadows");
			// Cube shadows are rendered in their own way.
			for (const int &index : p_render_data->cube_shadows) {
				_render_shadow_pass(p_render_data->render_shadows[index].light, p_render_data->shadow_atlas, p_render_data->render_shadows[index].pass, p_render_data->render_shadows[index].instances, lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, true, true, true, p_render_data->render_info, viewport_size, p_render_data->scene_data->cam_transform);
			}
		}

		if (p_render_data->directional_shadows.size()) {
			//open the pass for directional shadows
			light_storage->update_directional_shadow_atlas();
			RD::get_singleton()->draw_list_begin(light_storage->direction_shadow_get_fb(), RD::DRAW_CLEAR_DEPTH, Vector<Color>(), 0.0f);
			RD::get_singleton()->draw_list_end();
		}
	}

	// Render GI

	bool render_shadows = p_render_data->directional_shadows.size() || p_render_data->shadows.size();
	bool render_gi = rb.is_valid() && p_use_gi;

	if (render_shadows && render_gi) {
		RENDER_TIMESTAMP("Render GI + Render Directional/SpotLight Shadows (Parallel)");
	} else if (render_shadows) {
		RENDER_TIMESTAMP("Render Directional/SpotLight Shadows");
	} else if (render_gi) {
		RENDER_TIMESTAMP("Render GI");
	}

	//prepare shadow rendering
	if (render_shadows) {
		_render_shadow_begin();

		//render directional shadows
		for (uint32_t i = 0; i < p_render_data->directional_shadows.size(); i++) {
			_render_shadow_pass(p_render_data->render_shadows[p_render_data->directional_shadows[i]].light, p_render_data->shadow_atlas, p_render_data->render_shadows[p_render_data->directional_shadows[i]].pass, p_render_data->render_shadows[p_render_data->directional_shadows[i]].instances, lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, false, i == p_render_data->directional_shadows.size() - 1, false, p_render_data->render_info, viewport_size, p_render_data->scene_data->cam_transform);
		}
		//render positional shadows
		for (uint32_t i = 0; i < p_render_data->shadows.size(); i++) {
			_render_shadow_pass(p_render_data->render_shadows[p_render_data->shadows[i]].light, p_render_data->shadow_atlas, p_render_data->render_shadows[p_render_data->shadows[i]].pass, p_render_data->render_shadows[p_render_data->shadows[i]].instances, lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, i == 0, i == p_render_data->shadows.size() - 1, true, p_render_data->render_info, viewport_size, p_render_data->scene_data->cam_transform);
		}

		_render_shadow_process();
	}

	if (render_gi) {
		gi.process_gi(rb, p_normal_roughness_slices, p_voxel_gi_buffer_slices, p_render_data->environment, p_render_data->scene_data->view_count, p_render_data->scene_data->view_projection, p_render_data->scene_data->view_eye_offset, p_render_data->scene_data->cam_transform, *p_render_data->voxel_gi_instances);
	}

	if (render_shadows) {
		_render_shadow_end();
	}

	if (rb_data.is_valid() && ss_effects) {
		// Note, in multiview we're allocating buffers for each eye/view we're rendering.
		// This should allow most of the processing to happen in parallel even if we're doing
		// drawcalls per eye/view. It will all sync up at the barrier.

		if (p_use_ssil || p_use_ssr) {
			ss_effects->allocate_last_frame_buffer(rb, p_use_ssil, p_use_ssr);
		}

		if (p_use_ssao || p_use_ssil) {
			RENDER_TIMESTAMP("Prepare Depth for SSAO/SSIL");
			// Convert our depth buffer data to linear data in
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				ss_effects->downsample_depth(rb, v, p_render_data->scene_data->view_projection[v]);
			}

			if (p_use_ssao) {
				_process_ssao(rb, p_render_data->environment, p_normal_roughness_slices, p_render_data->scene_data->view_projection);
			}

			if (p_use_ssil) {
				_process_ssil(rb, p_render_data->environment, p_normal_roughness_slices, p_render_data->scene_data->view_projection, p_render_data->scene_data->cam_transform);
			}
		}

		if (p_use_sscs) {
			_process_sscs(rb, p_render_data->scene_data->view_projection, p_render_data->scene_data->cam_transform, p_render_data->contact_shadows, p_render_data->render_shadows, p_render_data->scene_data->taa_frame_count);
		}

		if (p_use_ssr) {
			_process_ssr(rb, p_render_data->environment, p_normal_roughness_slices, p_render_data->scene_data->view_projection, p_render_data->scene_data->view_eye_offset, p_render_data->scene_data->cam_transform);
		}
	}

	RENDER_TIMESTAMP("Pre Opaque Render");

	if (current_cluster_builder) {
		// Note: when rendering stereoscopic (multiview) we are using our combined frustum projection to create
		// our cluster data. We use reprojection in the shader to adjust for our left/right eye.
		// This only works as we don't filter our cluster by depth buffer.
		// If we ever make this optimization we should make it optional and only use it in mono.
		// What we win by filtering out a few lights, we loose by having to do the work double for stereo.
		current_cluster_builder->begin(p_render_data->scene_data->cam_transform, p_render_data->scene_data->cam_projection, !p_render_data->reflection_probe.is_valid());
	}

	bool using_shadows = true;

	if (p_render_data->reflection_probe.is_valid()) {
		if (!RSG::light_storage->reflection_probe_renders_shadows(light_storage->reflection_probe_instance_get_probe(p_render_data->reflection_probe))) {
			using_shadows = false;
		}
	} else {
		//do not render reflections when rendering a reflection probe
		light_storage->update_reflection_probe_buffer(p_render_data, *p_render_data->reflection_probes, p_render_data->scene_data->cam_transform.affine_inverse(), p_render_data->environment);
	}

	uint32_t directional_light_count = 0;
	uint32_t positional_light_count = 0;
	light_storage->update_light_buffers(p_render_data, *p_render_data->lights, p_render_data->scene_data->cam_transform, p_render_data->shadow_atlas, using_shadows, directional_light_count, positional_light_count, p_render_data->directional_light_soft_shadows);
	texture_storage->update_decal_buffer(*p_render_data->decals, p_render_data->scene_data->cam_transform);

	p_render_data->directional_light_count = directional_light_count;

	if (current_cluster_builder) {
		current_cluster_builder->bake_cluster();
	}

	if (rb_data.is_valid()) {
		RENDER_TIMESTAMP("Update Volumetric Fog");
		bool directional_shadows = RendererRD::LightStorage::get_singleton()->has_directional_shadows(directional_light_count);
		_update_volumetric_fog(rb, p_render_data->environment, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform, p_render_data->scene_data->prev_cam_transform.affine_inverse(), p_render_data->shadow_atlas, directional_light_count, directional_shadows, positional_light_count, p_render_data->voxel_gi_count, *p_render_data->fog_volumes);
	}
}

void RenderForwardClustered::_process_sss(Ref<RenderSceneBuffersRD> p_render_buffers, const Projection &p_camera) {
	ERR_FAIL_COND(p_render_buffers.is_null());

	Size2i internal_size = p_render_buffers->get_internal_size();
	bool can_use_effects = internal_size.x >= 8 && internal_size.y >= 8;

	if (!can_use_effects) {
		//just copy
		return;
	}

	p_render_buffers->allocate_blur_textures();

	for (uint32_t v = 0; v < p_render_buffers->get_view_count(); v++) {
		RID internal_texture = p_render_buffers->get_internal_texture(v);
		RID depth_texture = p_render_buffers->get_depth_texture(v);
		ss_effects->sub_surface_scattering(p_render_buffers, internal_texture, depth_texture, p_camera, internal_size);
	}
}

void RenderForwardClustered::_render_scene(RenderDataRD *p_render_data, const Color &p_default_bg_color) {
	GodotProfileZone("RenderForwardClustered::_render_scene");
	scene_state.used_uniform_buffer_count = 0;

	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	ERR_FAIL_NULL(p_render_data);

	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());
	Ref<RenderBufferDataForwardClustered> rb_data;
	if (rb->has_custom_data(RB_SCOPE_FORWARD_CLUSTERED)) {
		// Our forward clustered custom data buffer will only be available when we're rendering our normal view.
		// This will not be available when rendering reflection probes.
		rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	}
	bool is_reflection_probe = p_render_data->reflection_probe.is_valid();
	bool is_multiview = rb->get_view_count() > 1;

	static const int texture_multisamples[RSE::VIEWPORT_MSAA_MAX] = { 1, 2, 4, 8 };

	//first of all, make a new render pass
	//fill up ubo

	RENDER_TIMESTAMP("Prepare 3D Scene");

	// get info about our rendering effects
	bool ce_needs_motion_vectors = _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS);
	bool ce_needs_normal_roughness = _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_ROUGHNESS);
	bool ce_needs_separate_specular = _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_SEPARATE_SPECULAR);

	// sdfgi first
	_update_sdfgi(p_render_data);

	// assign render indices to voxel_gi_instances
	for (uint32_t i = 0; i < (uint32_t)p_render_data->voxel_gi_instances->size(); i++) {
		RID voxel_gi_instance = (*p_render_data->voxel_gi_instances)[i];
		gi.voxel_gi_instance_set_render_index(voxel_gi_instance, i);
	}

	// obtain cluster builder
	if (light_storage->owns_reflection_probe_instance(p_render_data->reflection_probe)) {
		current_cluster_builder = light_storage->reflection_probe_instance_get_cluster_builder(p_render_data->reflection_probe, &cluster_builder_shared);

		if (p_render_data->camera_attributes.is_valid()) {
			light_storage->reflection_probe_set_baked_exposure(light_storage->reflection_probe_instance_get_probe(p_render_data->reflection_probe), RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes));
		}
	} else if (rb_data.is_valid()) {
		current_cluster_builder = rb_data->cluster_builder;

		p_render_data->voxel_gi_count = 0;

		if (rb->has_custom_data(RB_SCOPE_SDFGI)) {
			Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
			if (sdfgi.is_valid()) {
				sdfgi->update_cascades();
				sdfgi->pre_process_gi(p_render_data->scene_data->cam_transform, p_render_data);
				sdfgi->update_light();
			}
		}

		gi.setup_voxel_gi_instances(p_render_data, p_render_data->render_buffers, p_render_data->scene_data->cam_transform, *p_render_data->voxel_gi_instances, p_render_data->voxel_gi_count);
	} else {
		ERR_PRINT("No render buffer nor reflection atlas, bug"); // Should never happen!
		current_cluster_builder = nullptr;
		return; // No point in continuing, we'll just crash.
	}

	ERR_FAIL_NULL(current_cluster_builder);

	p_render_data->cluster_buffer = current_cluster_builder->get_cluster_buffer();
	p_render_data->cluster_size = current_cluster_builder->get_cluster_size();
	p_render_data->cluster_max_elements = current_cluster_builder->get_max_cluster_elements();

	_update_vrs(rb);

	RENDER_TIMESTAMP("Setup 3D Scene");

	bool using_debug_mvs = get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS;
	bool using_taa = rb->get_use_taa();

	enum {
		SCALE_NONE,
		SCALE_FSR2,
		SCALE_MFX,
	} scale_type = SCALE_NONE;

	switch (rb->get_scaling_3d_mode()) {
		case RSE::VIEWPORT_SCALING_3D_MODE_FSR2:
			scale_type = SCALE_FSR2;
			break;
		case RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL:
#ifdef METAL_MFXTEMPORAL_ENABLED
			scale_type = SCALE_MFX;
#else
			scale_type = SCALE_NONE;
#endif
			break;
		default:
			break;
	}

	bool using_upscaling = scale_type != SCALE_NONE;

	// check if we need motion vectors
	bool motion_vectors_required;
	if (using_debug_mvs) {
		motion_vectors_required = true;
	} else if (ce_needs_motion_vectors) {
		motion_vectors_required = true;
	} else if (!is_reflection_probe && using_taa) {
		motion_vectors_required = true;
	} else if (!is_reflection_probe && using_upscaling) {
		motion_vectors_required = true;
	} else {
		motion_vectors_required = false;
	}

	//p_render_data->scene_data->subsurface_scatter_width = subsurface_scatter_size;
	p_render_data->scene_data->calculate_motion_vectors = motion_vectors_required;
	p_render_data->scene_data->directional_light_count = 0;
	p_render_data->scene_data->opaque_prepass_threshold = 0.99f;

	Size2i screen_size;
	RID color_framebuffer;
	RID color_only_framebuffer;
	RID depth_framebuffer;
	RendererRD::MaterialStorage::Samplers samplers;

	PassMode depth_pass_mode = PASS_MODE_DEPTH;
	uint32_t color_pass_flags = 0;
	Vector<Color> depth_pass_clear;
	bool using_separate_specular = false;
	bool using_ssao = !is_reflection_probe && p_render_data->environment.is_valid() && environment_get_ssao_enabled(p_render_data->environment);
	bool using_ssr = false;
	bool using_sscs = false;
	bool using_sdfgi = false;
	bool using_voxelgi = false;
	bool reverse_cull = p_render_data->scene_data->cam_transform.basis.determinant() < 0;
	bool using_ssil = !is_reflection_probe && p_render_data->environment.is_valid() && environment_get_ssil_enabled(p_render_data->environment);
	bool using_motion_pass = rb_data.is_valid() && using_upscaling;

	if (is_reflection_probe) {
		uint32_t resolution = light_storage->reflection_probe_instance_get_resolution(p_render_data->reflection_probe);
		screen_size.x = resolution;
		screen_size.y = resolution;

		color_framebuffer = light_storage->reflection_probe_instance_get_framebuffer(p_render_data->reflection_probe, p_render_data->reflection_probe_pass);
		color_only_framebuffer = color_framebuffer;
		depth_framebuffer = light_storage->reflection_probe_instance_get_depth_framebuffer(p_render_data->reflection_probe, p_render_data->reflection_probe_pass);

		if (light_storage->reflection_probe_is_interior(light_storage->reflection_probe_instance_get_probe(p_render_data->reflection_probe))) {
			p_render_data->environment = RID(); //no environment on interiors
		}

		reverse_cull = true; // for some reason our views are inverted
		samplers = RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default();

		// Indicate pipelines for reflection probes are required.
		global_pipeline_data_required.use_reflection_probes = true;
	} else {
		screen_size = rb->get_internal_size();

		if (p_render_data->scene_data->calculate_motion_vectors) {
			color_pass_flags |= COLOR_PASS_FLAG_MOTION_VECTORS;
			scene_shader.enable_advanced_shader_group();

			// Indicate pipelines for motion vectors are required.
			global_pipeline_data_required.use_motion_vectors = true;
		}

		if (p_render_data->voxel_gi_instances->size() > 0) {
			using_voxelgi = true;
		}

		if (p_render_data->environment.is_valid()) {
			if (environment_get_sdfgi_enabled(p_render_data->environment) && get_debug_draw_mode() != RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
				using_sdfgi = true;
			}
			if (environment_get_ssr_enabled(p_render_data->environment)) {
				if (!p_render_data->transparent_bg) {
					using_ssr = true;
				} else {
					WARN_PRINT_ONCE("Screen-space reflections are not supported in viewports with a transparent background. Disabling SSR in transparent viewport.");
				}
			}
		}

		if (GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/contact_shadow/enabled")) {
			using_sscs = true;
		}

		if (p_render_data->scene_data->view_count > 1) {
			color_pass_flags |= COLOR_PASS_FLAG_MULTIVIEW;
			// Try enabling here in case is_xr_enabled() returns false.
			scene_shader.shader.enable_group(SceneShaderForwardClustered::SHADER_GROUP_MULTIVIEW);

			// Indicate pipelines for multiview are required.
			global_pipeline_data_required.use_multiview = true;
		}

		color_framebuffer = rb_data->get_color_pass_fb(color_pass_flags);
		color_only_framebuffer = rb_data->get_color_only_fb();
		samplers = rb->get_samplers();
	}

	p_render_data->scene_data->emissive_exposure_normalization = -1.0;

	RD::get_singleton()->draw_command_begin_label("Render Setup");

	_setup_lightmaps(p_render_data, *p_render_data->lightmaps, p_render_data->scene_data->cam_transform);
	_setup_voxelgis(*p_render_data->voxel_gi_instances);
	uint32_t depth_prepass_uniform_buffer_index = _setup_environment(p_render_data, is_reflection_probe, screen_size, screen_size, p_default_bg_color, false);

	// May have changed due to the above (light buffer enlarged, as an example).
	_update_render_base_uniform_set();

	_fill_render_list(RENDER_LIST_OPAQUE, p_render_data, PASS_MODE_COLOR, using_sdfgi, using_sdfgi || using_voxelgi, using_motion_pass);
	const bool gdr_lod_sort = _gdr_gpu_lod_ready();
	// A reused persistent opaque layout already holds last frame's LOD-stable
	// opaque/motion sorted order (keys are unchanged), so only alpha needs the
	// per-frame depth sort after its traversal order was restored and depths
	// refreshed by the cached fill path.
	if (!gdr_render_list_opaque_reused) {
		render_list[RENDER_LIST_OPAQUE].sort_by_key(gdr_lod_sort);
		render_list[RENDER_LIST_MOTION].sort_by_key(gdr_lod_sort);
	}
	render_list[RENDER_LIST_ALPHA].sort_by_reverse_depth_and_priority();

	int *render_info = p_render_data->render_info ? p_render_data->render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE] : (int *)nullptr;
	_fill_instance_data(RENDER_LIST_OPAQUE, render_info);
	_fill_instance_data(RENDER_LIST_MOTION, render_info);
	_fill_instance_data(RENDER_LIST_ALPHA, render_info);

	RD::get_singleton()->draw_command_end_label();

	if (!is_reflection_probe) {
		if (using_voxelgi) {
			depth_pass_mode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI;
		} else if (p_render_data->environment.is_valid()) {
			if (using_ssr ||
					using_sdfgi ||
					environment_get_ssao_enabled(p_render_data->environment) ||
					using_ssil ||
					using_sscs ||
					ce_needs_normal_roughness ||
					get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER ||
					scene_state.used_normal_texture) {
				depth_pass_mode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS;
			}
		} else if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER || scene_state.used_normal_texture) {
			depth_pass_mode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS;
		}

		switch (depth_pass_mode) {
			case PASS_MODE_DEPTH: {
				depth_framebuffer = rb_data->get_depth_fb();
			} break;
			case PASS_MODE_DEPTH_NORMAL_ROUGHNESS: {
				depth_framebuffer = rb_data->get_depth_fb(RenderBufferDataForwardClustered::DEPTH_FB_ROUGHNESS);
				depth_pass_clear.push_back(Color(0, 0, 0, 0));
			} break;
			case PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI: {
				depth_framebuffer = rb_data->get_depth_fb(RenderBufferDataForwardClustered::DEPTH_FB_ROUGHNESS_VOXELGI);
				depth_pass_clear.push_back(Color(0, 0, 0, 0));
				depth_pass_clear.push_back(Color(0, 0, 0, 0));
			} break;
			default: {
			};
		}
	}

	bool using_sss = rb_data.is_valid() && !is_reflection_probe && scene_state.used_sss && ss_effects->sss_get_quality() != RSE::SUB_SURFACE_SCATTERING_QUALITY_DISABLED;

	if (using_sss && p_render_data->transparent_bg) {
		WARN_PRINT_ONCE("Sub-surface scattering is not supported in viewports with a transparent background. Disabling SSS in transparent viewport.");
		using_sss = false;
	}

	if ((using_sss || ce_needs_separate_specular) && !using_separate_specular) {
		using_separate_specular = true;
		color_pass_flags |= COLOR_PASS_FLAG_SEPARATE_SPECULAR;
		color_framebuffer = rb_data->get_color_pass_fb(color_pass_flags);
	}

	// Ensure this is allocated so we don't get a stutter the first time an object with SSS appears on screen.
	if (global_surface_data.sss_used && !is_reflection_probe) {
		rb_data->ensure_specular();
	}

	if (global_surface_data.normal_texture_used && !is_reflection_probe) {
		rb_data->ensure_normal_roughness_texture();
	}

	if (using_sss || using_separate_specular || scene_state.used_lightmap || scene_state.lightmaps_used > 0 || using_voxelgi || global_surface_data.sss_used) {
		scene_shader.enable_advanced_shader_group(p_render_data->scene_data->view_count > 1);
	}

	// Update the global pipeline requirements with all the features found to be in use in this scene.
	if (depth_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS || global_surface_data.normal_texture_used) {
		global_pipeline_data_required.use_normal_and_roughness = true;
	}

	if (scene_state.used_lightmap || scene_state.lightmaps_used > 0) {
		global_pipeline_data_required.use_lightmaps = true;
	}

	if (using_voxelgi) {
		global_pipeline_data_required.use_voxelgi = true;
	}

	if (using_separate_specular || global_surface_data.sss_used) {
		global_pipeline_data_required.use_separate_specular = true;
	}

	// Update the compiled pipelines if any of the requirements have changed.
	_update_dirty_geometry_pipelines();

	RID radiance_texture;
	bool draw_sky = false;
	bool draw_sky_fog_only = false;
	// We invert luminance_multiplier for sky so that we can combine it with exposure value.
	float sky_luminance_multiplier = 1.0 / rb->get_luminance_multiplier();
	float sky_brightness_multiplier = 1.0;

	Color clear_color;
	bool load_color = false;

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) {
		clear_color = Color(0, 0, 0, 1); //in overdraw mode, BG should always be black
	} else if (is_environment(p_render_data->environment)) {
		RSE::EnvironmentBG bg_mode = environment_get_background(p_render_data->environment);
		float bg_energy_multiplier = environment_get_bg_energy_multiplier(p_render_data->environment);
		bg_energy_multiplier *= environment_get_bg_intensity(p_render_data->environment);
		RSE::EnvironmentReflectionSource reflection_source = environment_get_reflection_source(p_render_data->environment);

		if (p_render_data->camera_attributes.is_valid()) {
			bg_energy_multiplier *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
		}

		switch (bg_mode) {
			case RSE::ENV_BG_CLEAR_COLOR:
			case RSE::ENV_BG_COLOR: {
				clear_color = bg_mode == RSE::ENV_BG_CLEAR_COLOR ? p_default_bg_color : environment_get_bg_color(p_render_data->environment);

				if (!p_render_data->transparent_bg && (rb->has_custom_data(RB_SCOPE_FOG) || environment_get_fog_enabled(p_render_data->environment))) {
					draw_sky_fog_only = true;
					RendererRD::MaterialStorage::get_singleton()->material_set_param(sky.sky_scene_state.fog_material, "clear_color", Variant(clear_color));
				}

				clear_color = clear_color.srgb_to_linear();
				clear_color.r *= bg_energy_multiplier;
				clear_color.g *= bg_energy_multiplier;
				clear_color.b *= bg_energy_multiplier;
			} break;
			case RSE::ENV_BG_SKY: {
				draw_sky = !p_render_data->transparent_bg;
			} break;
			case RSE::ENV_BG_CANVAS: {
				if (!is_reflection_probe) {
					RID texture = RendererRD::TextureStorage::get_singleton()->render_target_get_rd_texture(rb->get_render_target());
					bool convert_to_linear = !RendererRD::TextureStorage::get_singleton()->render_target_is_using_hdr(rb->get_render_target());
					copy_effects->copy_to_fb_rect(texture, color_only_framebuffer, Rect2i(), false, false, false, false, RID(), false, false, convert_to_linear);
				}
				load_color = true;
			} break;
			case RSE::ENV_BG_KEEP: {
				load_color = true;
			} break;
			case RSE::ENV_BG_CAMERA_FEED: {
			} break;
			default: {
			}
		}

		// setup sky if used for ambient, reflections, or background
		if (draw_sky || draw_sky_fog_only || (reflection_source == RSE::ENV_REFLECTION_SOURCE_BG && bg_mode == RSE::ENV_BG_SKY) || reflection_source == RSE::ENV_REFLECTION_SOURCE_SKY || environment_get_ambient_source(p_render_data->environment) == RSE::ENV_AMBIENT_SOURCE_SKY) {
			RENDER_TIMESTAMP("Setup Sky");
			RD::get_singleton()->draw_command_begin_label("Setup Sky");

			// Setup our sky render information for this frame/viewport
			sky.setup_sky(p_render_data, screen_size);

			sky_brightness_multiplier *= bg_energy_multiplier;

			RID sky_rid = environment_get_sky(p_render_data->environment);
			if (sky_rid.is_valid()) {
				sky.update_radiance_buffers(rb, p_render_data->environment, p_render_data->scene_data->cam_transform.origin, time, sky_luminance_multiplier, sky_brightness_multiplier);
				radiance_texture = sky.sky_get_radiance_texture_rd(sky_rid);
			} else {
				// do not try to draw sky if invalid
				draw_sky = false;
			}

			if (draw_sky || draw_sky_fog_only) {
				// update sky half/quarter res buffers (if required)
				sky.update_res_buffers(rb, p_render_data->environment, time, sky_luminance_multiplier, sky_brightness_multiplier);
			}

			RD::get_singleton()->draw_command_end_label();
		}

		if (bg_mode != RSE::ENV_BG_CLEAR_COLOR && bg_mode != RSE::ENV_BG_COLOR) {
			clear_color = clear_color.srgb_to_linear();
		}
	} else {
		clear_color = p_default_bg_color.srgb_to_linear();
	}

	// After this point clear_color has linear encoding.

	RSE::ViewportMSAA msaa = rb->get_msaa_3d();
	bool use_msaa = msaa != RSE::VIEWPORT_MSAA_DISABLED;

	bool ce_pre_opaque_resolved_color = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
	bool ce_post_opaque_resolved_color = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE);
	bool ce_pre_transparent_resolved_color = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);

	bool ce_pre_opaque_resolved_depth = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
	bool ce_post_opaque_resolved_depth = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE);
	bool ce_pre_transparent_resolved_depth = use_msaa && _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);

	bool debug_voxelgis = get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_ALBEDO || get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_LIGHTING || get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_EMISSION;
	bool debug_sdfgi_probes = get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_SDFGI_PROBES;
	bool force_depth_pre_pass = scene_state.used_opaque_stencil || using_ssao || using_ssr || using_sscs || using_ssil;
	bool depth_pre_pass = (force_depth_pre_pass || scene_shader.depth_prepass_enabled) && depth_framebuffer.is_valid();

	SceneShaderForwardClustered::ShaderSpecialization base_specialization = scene_shader.default_specialization;
	base_specialization.use_depth_fog = p_render_data->environment.is_valid() && environment_get_fog_mode(p_render_data->environment) == RSE::EnvironmentFogMode::ENV_FOG_MODE_DEPTH;

	if (depth_pre_pass) { //depth pre pass
		bool needs_pre_resolve = _needs_post_prepass_render(p_render_data, using_sdfgi || using_voxelgi);
		if (needs_pre_resolve) {
			RENDER_TIMESTAMP("GI + Render Depth Pre-Pass (Parallel)");
		} else {
			RENDER_TIMESTAMP("Render Depth Pre-Pass");
		}
		if (needs_pre_resolve) {
			//pre clear the depth framebuffer, as AMD (and maybe others?) use compute for it, and barrier other compute shaders.
			RD::get_singleton()->draw_list_begin(depth_framebuffer, RD::DRAW_CLEAR_ALL, depth_pass_clear, 0.0f);
			RD::get_singleton()->draw_list_end();
			//start compute processes here, so they run at the same time as depth pre-pass
			_post_prepass_render(p_render_data, using_sdfgi || using_voxelgi);
		}

		RD::get_singleton()->draw_command_begin_label("Render Depth Pre-Pass");

		RID rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_OPAQUE, nullptr, is_multiview, RID(), samplers, depth_prepass_uniform_buffer_index);

		bool finish_depth = using_ssao || using_ssil || using_sdfgi || using_voxelgi || ce_pre_opaque_resolved_depth || ce_post_opaque_resolved_depth;
		RenderListParameters render_list_params(render_list[RENDER_LIST_OPAQUE].elements.ptr(), render_list[RENDER_LIST_OPAQUE].element_info.ptr(), render_list[RENDER_LIST_OPAQUE].elements.size(), reverse_cull, depth_pass_mode, 0, rb_data.is_null(), p_render_data->directional_light_soft_shadows, rp_uniform_set, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, Vector2(), p_render_data->scene_data->lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, p_render_data->scene_data->view_count, 0, base_specialization, !is_reflection_probe);
		render_list_params.gdr_lod_camera_pos = p_render_data->scene_data->main_cam_transform.origin;
		_gdr_fill_render_list_frustum(&render_list_params, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform);
		_render_list_with_draw_list(&render_list_params, depth_framebuffer, RD::DrawFlags(needs_pre_resolve ? RD::DRAW_DEFAULT_ALL : RD::DRAW_CLEAR_ALL), depth_pass_clear, 0.0f, 0u, p_render_data->render_region);

		RD::get_singleton()->draw_command_end_label();

		if (use_msaa) {
			RENDER_TIMESTAMP("Resolve Depth Pre-Pass (MSAA)");
			RD::get_singleton()->draw_command_begin_label("Resolve Depth Pre-Pass (MSAA)");
			if (depth_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS || depth_pass_mode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI) {
				for (uint32_t v = 0; v < rb->get_view_count(); v++) {
					resolve_effects->resolve_gi(rb->get_depth_msaa(v), rb_data->get_normal_roughness_msaa(v), using_voxelgi ? rb_data->get_voxelgi_msaa(v) : RID(), rb->get_depth_texture(v), rb_data->get_normal_roughness(v), using_voxelgi ? rb_data->get_voxelgi(v) : RID(), rb->get_internal_size(), texture_multisamples[msaa]);
				}
			} else if (finish_depth) {
				for (uint32_t v = 0; v < rb->get_view_count(); v++) {
					resolve_effects->resolve_depth(rb->get_depth_msaa(v), rb->get_depth_texture(v), rb->get_internal_size(), texture_multisamples[msaa]);
				}
			}
			RD::get_singleton()->draw_command_end_label();
		}
	}

	{
		if (ce_pre_opaque_resolved_color) {
			// We haven't rendered color data yet so...
			WARN_PRINT_ONCE("Pre opaque rendering effects can't access resolved color buffers.");
		}

		if (ce_pre_opaque_resolved_depth && !depth_pre_pass) {
			// We haven't rendered depth data yet so...
			WARN_PRINT_ONCE("Pre opaque rendering effects can't access resolved depth buffers.");
		}

		RENDER_TIMESTAMP("Process Pre Opaque Compositor Effects");
		_process_compositor_effects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE, p_render_data);
	}

	RID normal_roughness_views[RendererSceneRender::MAX_RENDER_VIEWS];
	RID voxel_gi_views[RendererSceneRender::MAX_RENDER_VIEWS];

	if (rb_data.is_valid()) {
		if (rb_data->has_normal_roughness()) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				normal_roughness_views[v] = rb_data->get_normal_roughness(v);
			}
		}
		if (rb_data->has_voxelgi()) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				voxel_gi_views[v] = rb_data->get_voxelgi(v);
			}
		}
	}
	_pre_opaque_render(p_render_data, using_ssao, using_ssil, using_ssr, using_sscs, using_sdfgi || using_voxelgi, normal_roughness_views, voxel_gi_views);

	if (current_cluster_builder) {
		base_specialization.cluster_has_area_light = current_cluster_builder->get_cluster_count_by_type(ClusterBuilderRD::ELEMENT_TYPE_AREA_LIGHT) != 0;
	}

	RENDER_TIMESTAMP("Render Opaque Pass");

	RD::get_singleton()->draw_command_begin_label("Render Opaque Pass");

	p_render_data->scene_data->directional_light_count = p_render_data->directional_light_count;
	p_render_data->scene_data->opaque_prepass_threshold = 0.0f;

	// Shadow pass can change the base uniform set samplers.
	_update_render_base_uniform_set();

	uint32_t opaque_pass_uniform_buffer_index = _setup_environment(p_render_data, is_reflection_probe, screen_size, screen_size, p_default_bg_color, true, using_motion_pass);

	RID rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_OPAQUE, p_render_data, is_multiview, radiance_texture, samplers, opaque_pass_uniform_buffer_index, true);

	{
		bool render_motion_pass = !render_list[RENDER_LIST_MOTION].elements.is_empty();

		{
			Vector<Color> c;
			if (!load_color) {
				if (using_separate_specular || rb_data.is_valid()) {
					// Effects that rely on separate specular, like subsurface scattering, must clear the alpha to zero.
					clear_color.a = 0;
				}
				c.push_back(clear_color);

				if (rb_data.is_valid()) {
					c.push_back(Color(0, 0, 0, 0)); // Separate specular.
					c.push_back(Color(0, 0, 0, 0)); // Motion vector. Pushed to the clear color vector even if the framebuffer isn't bound.
				}
			}

			uint32_t opaque_color_pass_flags = using_motion_pass ? (color_pass_flags & ~uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS)) : color_pass_flags;
			RID opaque_framebuffer = using_motion_pass ? rb_data->get_color_pass_fb(opaque_color_pass_flags) : color_framebuffer;
			RenderListParameters render_list_params(render_list[RENDER_LIST_OPAQUE].elements.ptr(), render_list[RENDER_LIST_OPAQUE].element_info.ptr(), render_list[RENDER_LIST_OPAQUE].elements.size(), reverse_cull, PASS_MODE_COLOR, opaque_color_pass_flags, rb_data.is_null(), p_render_data->directional_light_soft_shadows, rp_uniform_set, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, Vector2(), p_render_data->scene_data->lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, p_render_data->scene_data->view_count, 0, base_specialization, !is_reflection_probe);
			render_list_params.gdr_lod_camera_pos = p_render_data->scene_data->main_cam_transform.origin;
			_gdr_fill_render_list_frustum(&render_list_params, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform);
			_render_list_with_draw_list(&render_list_params, opaque_framebuffer, RD::DrawFlags(load_color ? RD::DRAW_DEFAULT_ALL : RD::DRAW_CLEAR_COLOR_ALL) | (depth_pre_pass ? RD::DRAW_DEFAULT_ALL : RD::DRAW_CLEAR_DEPTH), c, 0.0f, 0u, p_render_data->render_region);
		}

		RD::get_singleton()->draw_command_end_label();

		if (using_motion_pass) {
			if (scale_type == SCALE_MFX) {
				motion_vectors_store->process(rb,
						p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform,
						p_render_data->scene_data->prev_cam_projection, p_render_data->scene_data->prev_cam_transform);
			} else {
				Vector<Color> motion_vector_clear_colors;
				motion_vector_clear_colors.push_back(Color(-1, -1, 0, 0));
				RD::get_singleton()->draw_list_begin(rb_data->get_velocity_only_fb(), RD::DRAW_CLEAR_ALL, motion_vector_clear_colors);
				RD::get_singleton()->draw_list_end();
			}
		}

		if (render_motion_pass) {
			RD::get_singleton()->draw_command_begin_label("Render Motion Pass");

			RENDER_TIMESTAMP("Render Motion Pass");

			rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_MOTION, p_render_data, is_multiview, radiance_texture, samplers, opaque_pass_uniform_buffer_index, true);

			RenderListParameters render_list_params(render_list[RENDER_LIST_MOTION].elements.ptr(), render_list[RENDER_LIST_MOTION].element_info.ptr(), render_list[RENDER_LIST_MOTION].elements.size(), reverse_cull, PASS_MODE_COLOR, color_pass_flags, rb_data.is_null(), p_render_data->directional_light_soft_shadows, rp_uniform_set, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, Vector2(), p_render_data->scene_data->lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, p_render_data->scene_data->view_count, 0, base_specialization, !is_reflection_probe);
			render_list_params.gdr_lod_camera_pos = p_render_data->scene_data->main_cam_transform.origin;
			_gdr_fill_render_list_frustum(&render_list_params, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform);
			_render_list_with_draw_list(&render_list_params, color_framebuffer);

			RD::get_singleton()->draw_command_end_label();
		}
	}

	{
		if (ce_post_opaque_resolved_color) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				RD::get_singleton()->texture_resolve_multisample(rb->get_color_msaa(v), rb->get_internal_texture(v));
			}
		}

		if (ce_post_opaque_resolved_depth) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				resolve_effects->resolve_depth(rb->get_depth_msaa(v), rb->get_depth_texture(v), rb->get_internal_size(), texture_multisamples[msaa]);
			}
		}

		RENDER_TIMESTAMP("Process Post Opaque Compositor Effects");
		_process_compositor_effects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE, p_render_data);
	}

	if (debug_voxelgis) {
		Projection dc;
		dc.set_depth_correction(true);
		Projection cm = (dc * p_render_data->scene_data->cam_projection) * Projection(p_render_data->scene_data->cam_transform.affine_inverse());
		RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(color_only_framebuffer);
		RD::get_singleton()->draw_command_begin_label("Debug VoxelGIs");
		for (int i = 0; i < (int)p_render_data->voxel_gi_instances->size(); i++) {
			gi.debug_voxel_gi((*p_render_data->voxel_gi_instances)[i], draw_list, color_only_framebuffer, cm, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_LIGHTING, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_EMISSION, 1.0);
		}
		RD::get_singleton()->draw_command_end_label();
		RD::get_singleton()->draw_list_end();
	}

	if (debug_sdfgi_probes) {
		Projection dc;
		dc.set_depth_correction(true);
		Projection cms[RendererSceneRender::MAX_RENDER_VIEWS];
		for (uint32_t v = 0; v < p_render_data->scene_data->view_count; v++) {
			cms[v] = (dc * p_render_data->scene_data->view_projection[v]) * Projection(p_render_data->scene_data->cam_transform.affine_inverse());
		}
		_debug_sdfgi_probes(rb, color_only_framebuffer, p_render_data->scene_data->view_count, cms);
	}

	if (draw_sky || draw_sky_fog_only) {
		RENDER_TIMESTAMP("Render Sky");

		RD::get_singleton()->draw_command_begin_label("Draw Sky");
		RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(color_only_framebuffer, RD::DRAW_DEFAULT_ALL, Vector<Color>(), 1.0f, 0u, p_render_data->render_region);

		sky.draw_sky(draw_list, rb, p_render_data->environment, color_only_framebuffer, time, sky_luminance_multiplier, sky_brightness_multiplier);

		RD::get_singleton()->draw_list_end();
		RD::get_singleton()->draw_command_end_label();
	}

	if (use_msaa) {
		RENDER_TIMESTAMP("Resolve MSAA");

		if (scene_state.used_screen_texture || using_separate_specular || ce_pre_transparent_resolved_color) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				RD::get_singleton()->texture_resolve_multisample(rb->get_color_msaa(v), rb->get_internal_texture(v));
			}
			if (using_separate_specular) {
				for (uint32_t v = 0; v < rb->get_view_count(); v++) {
					RD::get_singleton()->texture_resolve_multisample(rb_data->get_specular_msaa(v), rb_data->get_specular(v));
				}
			}
		}

		if (scene_state.used_depth_texture || scene_state.used_normal_texture || using_separate_specular || ce_needs_normal_roughness || ce_pre_transparent_resolved_depth) {
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				resolve_effects->resolve_depth(rb->get_depth_msaa(v), rb->get_depth_texture(v), rb->get_internal_size(), texture_multisamples[msaa]);
			}
		}
	}

	{
		RENDER_TIMESTAMP("Process Post Sky Compositor Effects");
		// Don't need to check for depth or color resolve here, we've already triggered it.
		_process_compositor_effects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY, p_render_data);
	}

	if (using_separate_specular) {
		if (using_sss) {
			RENDER_TIMESTAMP("Sub-Surface Scattering");
			RD::get_singleton()->draw_command_begin_label("Process Sub-Surface Scattering");
			_process_sss(rb, p_render_data->scene_data->cam_projection);
			RD::get_singleton()->draw_command_end_label();
		}

		{
			//just mix specular back
			RENDER_TIMESTAMP("Merge Specular");
			copy_effects->merge_specular(color_only_framebuffer, rb_data->get_specular(), !use_msaa ? RID() : rb->get_internal_texture(), RID(), p_render_data->scene_data->view_count);
		}
	}

	if (using_separate_specular && is_environment(p_render_data->environment) && (environment_get_background(p_render_data->environment) == RSE::ENV_BG_CANVAS)) {
		// Canvas background mode does not clear the color buffer, but copies over it. If screen-space specular effects are enabled and the background is blank,
		// this results in ghosting due to the separate specular buffer copy. Need to explicitly clear the specular buffer once we're done with it to fix it.
		RENDER_TIMESTAMP("Clear Separate Specular (Canvas Background Mode)");
		Vector<Color> blank_clear_color;
		blank_clear_color.push_back(Color(0.0, 0.0, 0.0));
		RD::get_singleton()->draw_list_begin(rb_data->get_specular_only_fb(), RD::DRAW_CLEAR_ALL, blank_clear_color);
		RD::get_singleton()->draw_list_end();
	}

	if (rb_data.is_valid() && using_upscaling) {
		// Make sure the upscaled texture is initialized, but not necessarily filled, before running screen copies
		// so it properly detect if a dedicated copy texture should be used.
		rb->ensure_upscaled();
	}

	if (scene_state.used_screen_texture || global_surface_data.screen_texture_used) {
		RENDER_TIMESTAMP("Copy Screen Texture");

		_render_buffers_ensure_screen_texture(p_render_data);

		if (scene_state.used_screen_texture) {
			// Copy screen texture to backbuffer so we can read from it
			_render_buffers_copy_screen_texture(p_render_data);
		}
	}

	if (scene_state.used_depth_texture || global_surface_data.depth_texture_used) {
		RENDER_TIMESTAMP("Copy Depth Texture");

		_render_buffers_ensure_depth_texture(p_render_data);

		if (scene_state.used_depth_texture) {
			// Copy depth texture to backbuffer so we can read from it
			_render_buffers_copy_depth_texture(p_render_data);
		}
	}

	{
		if (using_separate_specular) {
			// Our specular will be combined back in (and effects, subsurface scattering and/or ssr applied),
			// so if we've requested this, we need another copy.
			// Fairly unlikely scenario though.

			if (ce_pre_transparent_resolved_color) {
				for (uint32_t v = 0; v < rb->get_view_count(); v++) {
					RD::get_singleton()->texture_resolve_multisample(rb->get_color_msaa(v), rb->get_internal_texture(v));
				}
			}

			if (ce_pre_transparent_resolved_depth) {
				for (uint32_t v = 0; v < rb->get_view_count(); v++) {
					resolve_effects->resolve_depth(rb->get_depth_msaa(v), rb->get_depth_texture(v), rb->get_internal_size(), texture_multisamples[msaa]);
				}
			}
		}

		RENDER_TIMESTAMP("Process Pre Transparent Compositor Effects");
		_process_compositor_effects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT, p_render_data);
	}

	RENDER_TIMESTAMP("Render 3D Transparent Pass");

	RD::get_singleton()->draw_command_begin_label("Render 3D Transparent Pass");

	uint32_t transparent_pass_uniform_buffer_index = _setup_environment(p_render_data, is_reflection_probe, screen_size, screen_size, p_default_bg_color, false);

	rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_ALPHA, p_render_data, is_multiview, radiance_texture, samplers, transparent_pass_uniform_buffer_index, true);

	{
		uint32_t transparent_color_pass_flags = (color_pass_flags | uint32_t(COLOR_PASS_FLAG_TRANSPARENT)) & ~uint32_t(COLOR_PASS_FLAG_SEPARATE_SPECULAR);
		// Motion vectors should not be overwritten by transparent objects.
		transparent_color_pass_flags &= ~uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS);

		RID alpha_framebuffer = rb_data.is_valid() ? rb_data->get_color_pass_fb(transparent_color_pass_flags) : color_only_framebuffer;
		RenderListParameters render_list_params(render_list[RENDER_LIST_ALPHA].elements.ptr(), render_list[RENDER_LIST_ALPHA].element_info.ptr(), render_list[RENDER_LIST_ALPHA].elements.size(), reverse_cull, PASS_MODE_COLOR, transparent_color_pass_flags, rb_data.is_null(), p_render_data->directional_light_soft_shadows, rp_uniform_set, get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, Vector2(), p_render_data->scene_data->lod_distance_multiplier, p_render_data->scene_data->screen_mesh_lod_threshold, p_render_data->scene_data->view_count, 0, base_specialization, !is_reflection_probe);
		render_list_params.gdr_lod_camera_pos = p_render_data->scene_data->main_cam_transform.origin;
		_gdr_fill_render_list_frustum(&render_list_params, p_render_data->scene_data->cam_projection, p_render_data->scene_data->cam_transform);
		_render_list_with_draw_list(&render_list_params, alpha_framebuffer, RD::DRAW_DEFAULT_ALL, Vector<Color>(), 0.0f, 0u, p_render_data->render_region);
	}

	RD::get_singleton()->draw_command_end_label();

	if (rb_data.is_valid() && use_msaa) {
		RENDER_TIMESTAMP("> Resolve MSAA (Post-Transparent)");
		RD::get_singleton()->draw_command_begin_label("Resolve MSAA (Post-Transparent)");

		bool compositor_needs_resolved_depth = _compositor_effects_has_flag(p_render_data, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH, RSE::CompositorEffectCallbackType::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
		bool using_dof = RSG::camera_attributes->camera_attributes_uses_dof(p_render_data->camera_attributes);
		bool resolve_transparent_depth = (using_taa || using_upscaling || using_dof || compositor_needs_resolved_depth);
		bool resolve_velocity_buffer = (using_taa || using_upscaling || ce_needs_motion_vectors) && rb->has_velocity_buffer(true);

		RENDER_TIMESTAMP("Resolve Color");
		for (uint32_t v = 0; v < rb->get_view_count(); v++) {
			RD::get_singleton()->texture_resolve_multisample(rb->get_color_msaa(v), rb->get_internal_texture(v));
		}
		if (resolve_transparent_depth) {
			RENDER_TIMESTAMP("Resolve Depth");
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				resolve_effects->resolve_depth(rb->get_depth_msaa(v), rb->get_depth_texture(v), rb->get_internal_size(), texture_multisamples[msaa]);
			}
		}
		if (resolve_velocity_buffer) {
			RENDER_TIMESTAMP("Resolve Velocity Buffer");
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				RD::get_singleton()->texture_resolve_multisample(rb->get_velocity_buffer(true, v), rb->get_velocity_buffer(false, v));
			}
		}

		RENDER_TIMESTAMP("< Resolve MSAA (Post-Transparent)");
		RD::get_singleton()->draw_command_end_label();
	}

	RD::get_singleton()->draw_command_begin_label("Copy Framebuffer for SSIL/SSR");
	if (using_ssil || using_ssr) {
		RENDER_TIMESTAMP("Copy Final Framebuffer (SSIL/SSR)");
		_copy_framebuffer_to_ss_effects(rb, using_ssil, using_ssr);
	}
	RD::get_singleton()->draw_command_end_label();

	{
		RENDER_TIMESTAMP("Process Post Transparent Compositor Effects");
		_process_compositor_effects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_TRANSPARENT, p_render_data);
	}

	if (rb_data.is_valid() && (using_upscaling || using_taa)) {
		if (scale_type == SCALE_FSR2) {
			rb_data->ensure_fsr2(fsr2_effect);

			RID exposure;
			if (RSG::camera_attributes->camera_attributes_uses_auto_exposure(p_render_data->camera_attributes)) {
				exposure = luminance->get_current_luminance_buffer(rb);
			}

			RD::get_singleton()->draw_command_begin_label("FSR2");
			RENDER_TIMESTAMP("FSR2");

			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				real_t fov = p_render_data->scene_data->cam_projection.get_fov();
				real_t aspect = p_render_data->scene_data->cam_projection.get_aspect();
				real_t fovy = p_render_data->scene_data->cam_projection.get_fovy(fov, 1.0 / aspect);
				Vector2 jitter = p_render_data->scene_data->taa_jitter * Vector2(rb->get_internal_size()) * 0.5f;
				RendererRD::FSR2Effect::Parameters params;
				params.context = rb_data->get_fsr2_context();
				params.internal_size = rb->get_internal_size();
				params.sharpness = CLAMP(1.0f - (rb->get_fsr_sharpness() / 2.0f), 0.0f, 1.0f);
				params.color = rb->get_internal_texture(v);
				params.depth = rb->get_depth_texture(v);
				params.velocity = rb->get_velocity_buffer(false, v);
				params.reactive = rb->get_internal_texture_reactive(v);
				params.exposure = exposure;
				params.output = rb->get_upscaled_texture(v);
				params.z_near = p_render_data->scene_data->z_near;
				params.z_far = p_render_data->scene_data->z_far;
				params.fovy = fovy;
				params.jitter = jitter;
				params.delta_time = float(time_step);
				params.reset_accumulation = false; // FIXME: The engine does not provide a way to reset the accumulation.

				Projection correction;
				correction.set_depth_correction(true, true, false);

				const Projection &prev_proj = p_render_data->scene_data->prev_cam_projection;
				const Projection &cur_proj = p_render_data->scene_data->cam_projection;
				const Transform3D &prev_transform = p_render_data->scene_data->prev_cam_transform;
				const Transform3D &cur_transform = p_render_data->scene_data->cam_transform;
				params.reprojection = (correction * prev_proj) * prev_transform.affine_inverse() * cur_transform * (correction * cur_proj).inverse();

				fsr2_effect->upscale(params);
			}

			RD::get_singleton()->draw_command_end_label();
		} else if (scale_type == SCALE_MFX) {
#ifdef METAL_MFXTEMPORAL_ENABLED
			bool reset = rb_data->ensure_mfx_temporal(mfx_temporal_effect);

			RID exposure;
			if (RSG::camera_attributes->camera_attributes_uses_auto_exposure(p_render_data->camera_attributes)) {
				exposure = luminance->get_current_luminance_buffer(rb);
			}

			RD::get_singleton()->draw_command_begin_label("MetalFX Temporal");
			Vector2 jitter = p_render_data->scene_data->taa_jitter * Vector2(rb->get_internal_size()) * 0.5f;

			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				RendererRD::MFXTemporalEffect::Params params;
				params.src = rb->get_internal_texture(v);
				params.depth = rb->get_depth_texture(v);
				params.motion = rb->get_velocity_buffer(false, v);
				params.exposure = exposure;
				params.dst = rb->get_upscaled_texture(v);
				params.jitter_offset = jitter;
				params.reset = reset;

				mfx_temporal_effect->process(rb_data->get_mfx_temporal_context(), params);
			}

			RD::get_singleton()->draw_command_end_label();
#endif
		} else if (using_taa) {
			RD::get_singleton()->draw_command_begin_label("TAA");
			RENDER_TIMESTAMP("TAA");
			taa->process(rb, rb->get_base_data_format(), p_render_data->scene_data->z_near, p_render_data->scene_data->z_far);
			RD::get_singleton()->draw_command_end_label();
		}
	}

	if (rb_data.is_valid()) {
		_debug_draw_cluster(rb);

		RENDER_TIMESTAMP("Tonemap");

		_render_buffers_post_process_and_tonemap(p_render_data);
	}

	if (rb_data.is_valid()) {
		_render_buffers_debug_draw(p_render_data);

		if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_SDFGI && rb->has_custom_data(RB_SCOPE_SDFGI)) {
			Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
			Vector<RID> view_rids;

			// SDFGI renders at internal resolution, need to check if our debug correctly supports outputting upscaled.
			Size2i size = rb->get_internal_size();
			RID source_texture = rb->get_internal_texture();
			for (uint32_t v = 0; v < rb->get_view_count(); v++) {
				view_rids.push_back(rb->get_internal_texture(v));
			}

			sdfgi->debug_draw(p_render_data->scene_data->view_count, p_render_data->scene_data->view_projection, p_render_data->scene_data->cam_transform, size.x, size.y, rb->get_render_target(), source_texture, view_rids);
		}
	}
}

void RenderForwardClustered::_render_buffers_debug_draw(const RenderDataRD *p_render_data) {
	RendererRD::TextureStorage *texture_storage = RendererRD::TextureStorage::get_singleton();

	Ref<RenderSceneBuffersRD> rb = p_render_data->render_buffers;
	ERR_FAIL_COND(rb.is_null());

	Ref<RenderBufferDataForwardClustered> rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
	ERR_FAIL_COND(rb_data.is_null());

	RendererSceneRenderRD::_render_buffers_debug_draw(p_render_data);

	RID render_target = rb->get_render_target();

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_SSAO && rb->has_texture(RB_SCOPE_SSAO, RB_FINAL)) {
		RID final = rb->get_texture_slice(RB_SCOPE_SSAO, RB_FINAL, 0, 0);
		Size2i rtsize = texture_storage->render_target_get_size(render_target);
		copy_effects->copy_to_fb_rect(final, texture_storage->render_target_get_rd_framebuffer(render_target), Rect2(Vector2(), rtsize), false, true);
	}

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_SSIL && rb->has_texture(RB_SCOPE_SSIL, RB_FINAL)) {
		RID final = rb->get_texture_slice(RB_SCOPE_SSIL, RB_FINAL, 0, 0);
		Size2i rtsize = texture_storage->render_target_get_size(render_target);
		copy_effects->copy_to_fb_rect(final, texture_storage->render_target_get_rd_framebuffer(render_target), Rect2(Vector2(), rtsize), false, false);
	}

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_GI_BUFFER && rb->has_texture(RB_SCOPE_GI, RB_TEX_AMBIENT)) {
		Size2i rtsize = texture_storage->render_target_get_size(render_target);
		RID ambient_texture = rb->get_texture(RB_SCOPE_GI, RB_TEX_AMBIENT);
		RID reflection_texture = rb->get_texture(RB_SCOPE_GI, RB_TEX_REFLECTION);
		copy_effects->copy_to_fb_rect(ambient_texture, texture_storage->render_target_get_rd_framebuffer(render_target), Rect2(Vector2(), rtsize), false, false, false, true, reflection_texture, rb->get_view_count() > 1);
	}
}

void RenderForwardClustered::_render_shadow_pass(RID p_light, RID p_shadow_atlas, int p_pass, const PagedArray<RenderGeometryInstance *> &p_instances, float p_lod_distance_multiplier, float p_screen_mesh_lod_threshold, bool p_open_pass, bool p_close_pass, bool p_clear_region, RenderingServerTypes::RenderInfo *p_render_info, const Size2i &p_viewport_size, const Transform3D &p_main_cam_transform) {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	ERR_FAIL_COND(!light_storage->owns_light_instance(p_light));

	RID base = light_storage->light_instance_get_base_light(p_light);

	Rect2i atlas_rect;
	uint32_t atlas_size = 1;
	RID atlas_fb;

	bool reverse_cull_face = light_storage->light_get_reverse_cull_face_mode(base);
	bool using_dual_paraboloid = false;
	bool using_dual_paraboloid_flip = false;
	Vector2i dual_paraboloid_offset;
	RID render_fb;
	RID render_texture;
	float zfar;

	bool use_pancake = false;
	bool render_cubemap = false;
	bool finalize_cubemap = false;

	bool flip_y = false;

	Projection light_projection;
	Transform3D light_transform;

	if (light_storage->light_get_type(base) == RSE::LIGHT_DIRECTIONAL) {
		//set pssm stuff
		uint64_t last_scene_shadow_pass = light_storage->light_instance_get_shadow_pass(p_light);
		if (last_scene_shadow_pass != get_scene_pass()) {
			light_storage->light_instance_set_directional_rect(p_light, light_storage->get_directional_shadow_rect());
			light_storage->directional_shadow_increase_current_light();
			light_storage->light_instance_set_shadow_pass(p_light, get_scene_pass());
		}

		use_pancake = light_storage->light_get_param(base, RSE::LIGHT_PARAM_SHADOW_PANCAKE_SIZE) > 0;
		light_projection = light_storage->light_instance_get_shadow_camera(p_light, p_pass);
		light_transform = light_storage->light_instance_get_shadow_transform(p_light, p_pass);

		atlas_rect = light_storage->light_instance_get_directional_rect(p_light);

		if (light_storage->light_directional_get_shadow_mode(base) == RSE::LIGHT_DIRECTIONAL_SHADOW_PARALLEL_4_SPLITS) {
			atlas_rect.size.width /= 2;
			atlas_rect.size.height /= 2;

			if (p_pass == 1) {
				atlas_rect.position.x += atlas_rect.size.width;
			} else if (p_pass == 2) {
				atlas_rect.position.y += atlas_rect.size.height;
			} else if (p_pass == 3) {
				atlas_rect.position += atlas_rect.size;
			}
		} else if (light_storage->light_directional_get_shadow_mode(base) == RSE::LIGHT_DIRECTIONAL_SHADOW_PARALLEL_2_SPLITS) {
			atlas_rect.size.height /= 2;

			if (p_pass == 0) {
			} else {
				atlas_rect.position.y += atlas_rect.size.height;
			}
		}

		float directional_shadow_size = light_storage->directional_shadow_get_size();
		Rect2 atlas_rect_norm = atlas_rect;
		atlas_rect_norm.position /= directional_shadow_size;
		atlas_rect_norm.size /= directional_shadow_size;
		light_storage->light_instance_set_directional_shadow_atlas_rect(p_light, p_pass, atlas_rect_norm);

		zfar = RSG::light_storage->light_get_param(base, RSE::LIGHT_PARAM_RANGE);

		render_fb = light_storage->direction_shadow_get_fb();
		render_texture = RID();
		flip_y = true;

	} else {
		//set from shadow atlas

		ERR_FAIL_COND(!light_storage->owns_shadow_atlas(p_shadow_atlas));
		ERR_FAIL_COND(!light_storage->shadow_atlas_owns_light_instance(p_shadow_atlas, p_light));

		RSG::light_storage->shadow_atlas_update(p_shadow_atlas);

		uint32_t key = light_storage->shadow_atlas_get_light_instance_key(p_shadow_atlas, p_light);

		uint32_t quadrant = (key >> RendererRD::LightStorage::QUADRANT_SHIFT) & 0x3;
		uint32_t shadow = key & RendererRD::LightStorage::SHADOW_INDEX_MASK;
		uint32_t subdivision = light_storage->shadow_atlas_get_quadrant_subdivision(p_shadow_atlas, quadrant);

		ERR_FAIL_INDEX((int)shadow, light_storage->shadow_atlas_get_quadrant_shadow_size(p_shadow_atlas, quadrant));

		uint32_t shadow_atlas_size = light_storage->shadow_atlas_get_size(p_shadow_atlas);
		uint32_t quadrant_size = shadow_atlas_size >> 1;

		atlas_rect.position.x = (quadrant & 1) * quadrant_size;
		atlas_rect.position.y = (quadrant >> 1) * quadrant_size;

		uint32_t shadow_size = (quadrant_size / subdivision);
		atlas_rect.position.x += (shadow % subdivision) * shadow_size;
		atlas_rect.position.y += (shadow / subdivision) * shadow_size;

		atlas_rect.size.width = shadow_size;
		atlas_rect.size.height = shadow_size;

		zfar = light_storage->light_get_param(base, RSE::LIGHT_PARAM_RANGE);

		if (light_storage->light_get_type(base) == RSE::LIGHT_OMNI) {
			bool wrap = (shadow + 1) % subdivision == 0;
			dual_paraboloid_offset = wrap ? Vector2i(1 - subdivision, 1) : Vector2i(1, 0);

			if (light_storage->light_omni_get_shadow_mode(base) == RSE::LIGHT_OMNI_SHADOW_CUBE) {
				render_texture = light_storage->get_cubemap(shadow_size / 2);
				render_fb = light_storage->get_cubemap_fb(shadow_size / 2, p_pass);

				light_projection = light_storage->light_instance_get_shadow_camera(p_light, p_pass);
				light_transform = light_storage->light_instance_get_shadow_transform(p_light, p_pass);
				render_cubemap = true;
				finalize_cubemap = p_pass == 5;
				atlas_fb = light_storage->shadow_atlas_get_fb(p_shadow_atlas);

				atlas_size = shadow_atlas_size;

				if (p_pass == 0) {
					_render_shadow_begin();
				}

			} else {
				atlas_rect.position.x += 1;
				atlas_rect.position.y += 1;
				atlas_rect.size.x -= 2;
				atlas_rect.size.y -= 2;

				atlas_rect.position += p_pass * atlas_rect.size * dual_paraboloid_offset;

				light_projection = light_storage->light_instance_get_shadow_camera(p_light, 0);
				light_transform = light_storage->light_instance_get_shadow_transform(p_light, 0);

				using_dual_paraboloid = true;
				using_dual_paraboloid_flip = p_pass == 1;
				render_fb = light_storage->shadow_atlas_get_fb(p_shadow_atlas);
				flip_y = true;
			}

		} else if (light_storage->light_get_type(base) == RSE::LIGHT_SPOT) {
			light_projection = light_storage->light_instance_get_shadow_camera(p_light, 0);
			light_transform = light_storage->light_instance_get_shadow_transform(p_light, 0);

			render_fb = light_storage->shadow_atlas_get_fb(p_shadow_atlas);

			flip_y = true;
		} else if (light_storage->light_get_type(base) == RSE::LIGHT_AREA) {
			Vector2 area_size = light_storage->light_area_get_size(base);

			zfar = light_storage->light_get_param(base, RSE::LIGHT_PARAM_RANGE) + area_size.length() / 2.0;

			light_transform = light_storage->light_instance_get_shadow_transform(p_light, 0);

			light_projection = light_storage->light_instance_get_shadow_camera(p_light, 0);

			render_fb = light_storage->shadow_atlas_get_fb(p_shadow_atlas);

			flip_y = true;

			using_dual_paraboloid = true;
		}
	}

	if (render_cubemap) {
		//rendering to cubemap
		_render_shadow_append(render_fb, p_instances, light_projection, light_transform, zfar, 0, 0, reverse_cull_face, false, false, use_pancake, p_lod_distance_multiplier, p_screen_mesh_lod_threshold, Rect2(), false, true, true, true, p_render_info, p_viewport_size, p_main_cam_transform);
		if (finalize_cubemap) {
			_render_shadow_process();
			_render_shadow_end();
			//reblit
			Rect2 atlas_rect_norm = atlas_rect;
			atlas_rect_norm.position /= float(atlas_size);
			atlas_rect_norm.size /= float(atlas_size);
			copy_effects->copy_cubemap_to_dp(render_texture, atlas_fb, atlas_rect_norm, atlas_rect.size, light_projection.get_z_near(), zfar, false);
			atlas_rect_norm.position += Vector2(dual_paraboloid_offset) * atlas_rect_norm.size;
			copy_effects->copy_cubemap_to_dp(render_texture, atlas_fb, atlas_rect_norm, atlas_rect.size, light_projection.get_z_near(), zfar, true);

			//restore transform so it can be properly used
			light_storage->light_instance_set_shadow_transform(p_light, Projection(), light_storage->light_instance_get_base_transform(p_light), zfar, 0, 0, 0);
		}

	} else {
		//render shadow
		_render_shadow_append(render_fb, p_instances, light_projection, light_transform, zfar, 0, 0, reverse_cull_face, using_dual_paraboloid, using_dual_paraboloid_flip, use_pancake, p_lod_distance_multiplier, p_screen_mesh_lod_threshold, atlas_rect, flip_y, p_clear_region, p_open_pass, p_close_pass, p_render_info, p_viewport_size, p_main_cam_transform);
	}
}

void RenderForwardClustered::_render_shadow_begin() {
	scene_state.shadow_passes.clear();
	RD::get_singleton()->draw_command_begin_label("Shadow Setup");
	_update_render_base_uniform_set();

	render_list[RENDER_LIST_SECONDARY].clear();
	// No need to reset scene_state.curr_gpu_ptr or scene_state.instance_buffer[RENDER_LIST_SECONDARY]
	// because _fill_instance_data will do that if it detects p_offset == 0u.
}

void RenderForwardClustered::_render_shadow_append(RID p_framebuffer, const PagedArray<RenderGeometryInstance *> &p_instances, const Projection &p_projection, const Transform3D &p_transform, float p_zfar, float p_bias, float p_normal_bias, bool p_reverse_cull_face, bool p_use_dp, bool p_use_dp_flip, bool p_use_pancake, float p_lod_distance_multiplier, float p_screen_mesh_lod_threshold, const Rect2i &p_rect, bool p_flip_y, bool p_clear_region, bool p_begin, bool p_end, RenderingServerTypes::RenderInfo *p_render_info, const Size2i &p_viewport_size, const Transform3D &p_main_cam_transform) {
	SceneState::ShadowPass shadow_pass;

	RenderSceneDataRD scene_data;
	scene_data.flip_y = !p_flip_y; // Q: Why is this inverted? Do we assume flip in shadow logic?
	scene_data.cam_projection = p_projection;
	scene_data.cam_transform = p_transform;
	scene_data.view_projection[0] = p_projection;
	scene_data.z_far = p_zfar;
	scene_data.z_near = 0.0;
	scene_data.lod_distance_multiplier = p_lod_distance_multiplier;
	scene_data.dual_paraboloid_side = p_use_dp_flip ? -1 : 1;
	scene_data.opaque_prepass_threshold = 0.1f;
	scene_data.time = time;
	scene_data.time_step = time_step;
	scene_data.main_cam_transform = p_main_cam_transform;
	scene_data.shadow_pass = true;

	RenderDataRD render_data;
	render_data.scene_data = &scene_data;
	render_data.cluster_size = 1;
	render_data.cluster_max_elements = 32;
	render_data.instances = &p_instances;
	render_data.render_info = p_render_info;

	Size2i screen_size = RD::get_singleton()->framebuffer_get_size(p_framebuffer);
	Size2i viewport_size = p_rect.size;
	if (viewport_size == Size2()) {
		viewport_size = screen_size;
	}
	uint32_t uniform_buffer_index = _setup_environment(&render_data, true, screen_size, viewport_size, Color(), false, false, p_use_pancake);

	if (get_debug_draw_mode() == RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
		scene_data.screen_mesh_lod_threshold = 0.0;
	} else {
		scene_data.screen_mesh_lod_threshold = p_screen_mesh_lod_threshold;
	}

	PassMode pass_mode = p_use_dp ? PASS_MODE_SHADOW_DP : PASS_MODE_SHADOW;

	uint32_t render_list_from = render_list[RENDER_LIST_SECONDARY].elements.size();
	_fill_render_list(RENDER_LIST_SECONDARY, &render_data, pass_mode, false, false, false, true);
	uint32_t render_list_size = render_list[RENDER_LIST_SECONDARY].elements.size() - render_list_from;
	render_list[RENDER_LIST_SECONDARY].sort_by_key_range(render_list_from, render_list_size);
	_fill_instance_data(RENDER_LIST_SECONDARY, p_render_info ? p_render_info->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW] : (int *)nullptr, render_list_from, render_list_size, false);

	{
		//regular forward for now
		bool flip_cull = p_use_dp_flip;
		if (p_flip_y) {
			flip_cull = !flip_cull;
		}

		if (p_reverse_cull_face) {
			flip_cull = !flip_cull;
		}

		shadow_pass.element_from = render_list_from;
		shadow_pass.element_count = render_list_size;
		shadow_pass.flip_cull = flip_cull;
		shadow_pass.pass_mode = pass_mode;

		shadow_pass.rp_uniform_set = RID(); //will be filled later when instance buffer is complete
		shadow_pass.screen_mesh_lod_threshold = scene_data.screen_mesh_lod_threshold;
		shadow_pass.lod_distance_multiplier = scene_data.lod_distance_multiplier;

		shadow_pass.framebuffer = p_framebuffer;
		shadow_pass.clear_depth = p_begin || p_clear_region;
		shadow_pass.rect = p_rect;

		shadow_pass.uniform_buffer_index = uniform_buffer_index;

		scene_state.shadow_passes.push_back(shadow_pass);
	}
}

void RenderForwardClustered::_render_shadow_process() {
	RenderingDevice *rd = RenderingDevice::get_singleton();
	if (scene_state.instance_buffer[RENDER_LIST_SECONDARY].get_size(0u) > 0u) {
		rd->buffer_flush(scene_state.instance_buffer[RENDER_LIST_SECONDARY]._get(0u));
	}

	//render shadows one after the other, so this can be done un-barriered and the driver can optimize (as well as allow us to run compute at the same time)

	for (uint32_t i = 0; i < scene_state.shadow_passes.size(); i++) {
		//render passes need to be configured after instance buffer is done, since they need the latest version
		SceneState::ShadowPass &shadow_pass = scene_state.shadow_passes[i];
		shadow_pass.rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_SECONDARY, nullptr, false, RID(), RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default(), shadow_pass.uniform_buffer_index, false);
	}

	RD::get_singleton()->draw_command_end_label();
}
void RenderForwardClustered::_render_shadow_end() {
	RD::get_singleton()->draw_command_begin_label("Shadow Render");

	for (SceneState::ShadowPass &shadow_pass : scene_state.shadow_passes) {
		RenderListParameters render_list_parameters(render_list[RENDER_LIST_SECONDARY].elements.ptr() + shadow_pass.element_from, render_list[RENDER_LIST_SECONDARY].element_info.ptr() + shadow_pass.element_from, shadow_pass.element_count, shadow_pass.flip_cull, shadow_pass.pass_mode, 0, true, false, shadow_pass.rp_uniform_set, false, Vector2(), shadow_pass.lod_distance_multiplier, shadow_pass.screen_mesh_lod_threshold, 1, shadow_pass.element_from);
		_render_list_with_draw_list(&render_list_parameters, shadow_pass.framebuffer, shadow_pass.clear_depth ? RD::DRAW_CLEAR_DEPTH : RD::DRAW_DEFAULT_ALL, Vector<Color>(), 0.0f, 0, shadow_pass.rect);
	}

	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_render_particle_collider_heightfield(RID p_fb, const Transform3D &p_cam_transform, const Projection &p_cam_projection, const PagedArray<RenderGeometryInstance *> &p_instances) {
	RENDER_TIMESTAMP("Setup GPUParticlesCollisionHeightField3D");

	RD::get_singleton()->draw_command_begin_label("Render Collider Heightfield");

	RenderSceneDataRD scene_data;
	scene_data.flip_y = true;
	scene_data.cam_projection = p_cam_projection;
	scene_data.cam_transform = p_cam_transform;
	scene_data.view_projection[0] = p_cam_projection;
	scene_data.z_near = 0.0;
	scene_data.z_far = p_cam_projection.get_z_far();
	scene_data.dual_paraboloid_side = 0;
	scene_data.opaque_prepass_threshold = 0.0;
	scene_data.time = time;
	scene_data.time_step = time_step;
	scene_data.main_cam_transform = p_cam_transform;
	scene_data.shadow_pass = true; // Not a shadow pass, but should be treated like one.

	RenderDataRD render_data;
	render_data.scene_data = &scene_data;
	render_data.cluster_size = 1;
	render_data.cluster_max_elements = 32;
	render_data.instances = &p_instances;

	_update_render_base_uniform_set();

	Size2i screen_size = RD::get_singleton()->framebuffer_get_size(p_fb);
	uint32_t uniform_buffer_index = _setup_environment(&render_data, true, screen_size, screen_size, Color(), false, false, false);

	PassMode pass_mode = PASS_MODE_SHADOW;

	_fill_render_list(RENDER_LIST_SECONDARY, &render_data, pass_mode);
	render_list[RENDER_LIST_SECONDARY].sort_by_key();
	_fill_instance_data(RENDER_LIST_SECONDARY);

	RID rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_SECONDARY, nullptr, false, RID(), RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default(), uniform_buffer_index);

	RENDER_TIMESTAMP("Render Collider Heightfield");

	{
		//regular forward for now
		RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].element_info.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), false, pass_mode, 0, true, false, rp_uniform_set);
		_render_list_with_draw_list(&render_list_params, p_fb, RD::DRAW_CLEAR_ALL);
	}
	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_render_material(const Transform3D &p_cam_transform, const Projection &p_cam_projection, bool p_cam_orthogonal, const PagedArray<RenderGeometryInstance *> &p_instances, RID p_framebuffer, const Rect2i &p_region, float p_exposure_normalization) {
	RENDER_TIMESTAMP("Setup Rendering 3D Material");

	RD::get_singleton()->draw_command_begin_label("Render 3D Material");

	RenderSceneDataRD scene_data;
	scene_data.cam_projection = p_cam_projection;
	scene_data.cam_transform = p_cam_transform;
	scene_data.view_projection[0] = p_cam_projection;
	scene_data.dual_paraboloid_side = 0;
	scene_data.material_uv2_mode = false;
	scene_data.opaque_prepass_threshold = 0.0f;
	scene_data.emissive_exposure_normalization = p_exposure_normalization;
	scene_data.time = time;
	scene_data.time_step = time_step;
	scene_data.main_cam_transform = p_cam_transform;

	RenderDataRD render_data;
	render_data.scene_data = &scene_data;
	render_data.cluster_size = 1;
	render_data.cluster_max_elements = 32;
	render_data.instances = &p_instances;

	scene_shader.enable_advanced_shader_group();

	_update_render_base_uniform_set();

	Size2i screen_size = RD::get_singleton()->framebuffer_get_size(p_framebuffer);
	Size2i viewport_size = p_region.size;
	if (viewport_size == Size2()) {
		viewport_size = screen_size;
	}
	uint32_t uniform_buffer_index = _setup_environment(&render_data, true, screen_size, viewport_size, Color());

	PassMode pass_mode = PASS_MODE_DEPTH_MATERIAL;
	_fill_render_list(RENDER_LIST_SECONDARY, &render_data, pass_mode);
	render_list[RENDER_LIST_SECONDARY].sort_by_key();
	_fill_instance_data(RENDER_LIST_SECONDARY);

	RID rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_SECONDARY, nullptr, false, RID(), RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default(), uniform_buffer_index);

	RENDER_TIMESTAMP("Render 3D Material");

	{
		RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].element_info.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), true, pass_mode, 0, true, false, rp_uniform_set);
		//regular forward for now
		Vector<Color> clear = {
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0)
		};

		RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(p_framebuffer, RD::DRAW_CLEAR_ALL, clear, 0.0f, 0, p_region);
		_render_list(draw_list, RD::get_singleton()->framebuffer_get_format(p_framebuffer), &render_list_params, 0, render_list_params.element_count);
		RD::get_singleton()->draw_list_end();
	}

	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_render_uv2(const PagedArray<RenderGeometryInstance *> &p_instances, RID p_framebuffer, const Rect2i &p_region) {
	RENDER_TIMESTAMP("Setup Rendering UV2");

	RD::get_singleton()->draw_command_begin_label("Render UV2");

	RenderSceneDataRD scene_data;
	scene_data.dual_paraboloid_side = 0;
	scene_data.material_uv2_mode = true;
	scene_data.opaque_prepass_threshold = 0.0;
	scene_data.emissive_exposure_normalization = -1.0;

	RenderDataRD render_data;
	render_data.scene_data = &scene_data;
	render_data.cluster_size = 1;
	render_data.cluster_max_elements = 32;
	render_data.instances = &p_instances;

	scene_shader.enable_advanced_shader_group();

	_update_render_base_uniform_set();

	Size2i screen_size = RD::get_singleton()->framebuffer_get_size(p_framebuffer);
	Size2i viewport_size = p_region.size;
	if (viewport_size == Size2()) {
		viewport_size = screen_size;
	}
	uint32_t uniform_buffer_index = _setup_environment(&render_data, true, screen_size, viewport_size, Color());

	PassMode pass_mode = PASS_MODE_DEPTH_MATERIAL;
	_fill_render_list(RENDER_LIST_SECONDARY, &render_data, pass_mode);
	render_list[RENDER_LIST_SECONDARY].sort_by_key();
	_fill_instance_data(RENDER_LIST_SECONDARY);

	RID rp_uniform_set = _setup_render_pass_uniform_set(RENDER_LIST_SECONDARY, nullptr, false, RID(), RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default(), uniform_buffer_index);

	RENDER_TIMESTAMP("Render 3D Material");

	{
		RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].element_info.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), true, pass_mode, 0, true, false, rp_uniform_set, true);
		//regular forward for now
		Vector<Color> clear = {
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0),
			Color(0, 0, 0, 0)
		};
		RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(p_framebuffer, RD::DRAW_CLEAR_ALL, clear, 0.0f, 0, p_region);

		const int uv_offset_count = 9;
		static const Vector2 uv_offsets[uv_offset_count] = {
			Vector2(-1, 1),
			Vector2(1, 1),
			Vector2(1, -1),
			Vector2(-1, -1),
			Vector2(-1, 0),
			Vector2(1, 0),
			Vector2(0, -1),
			Vector2(0, 1),
			Vector2(0, 0),

		};

		for (int i = 0; i < uv_offset_count; i++) {
			Vector2 ofs = uv_offsets[i];
			ofs.x /= p_region.size.width;
			ofs.y /= p_region.size.height;
			render_list_params.uv_offset = ofs;
			_render_list(draw_list, RD::get_singleton()->framebuffer_get_format(p_framebuffer), &render_list_params, 0, render_list_params.element_count); //first wireframe, for pseudo conservative
		}
		render_list_params.uv_offset = Vector2();
		render_list_params.force_wireframe = false;
		_render_list(draw_list, RD::get_singleton()->framebuffer_get_format(p_framebuffer), &render_list_params, 0, render_list_params.element_count); //second regular triangles

		RD::get_singleton()->draw_list_end();
	}

	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::_render_sdfgi(Ref<RenderSceneBuffersRD> p_render_buffers, const Vector3i &p_from, const Vector3i &p_size, const AABB &p_bounds, const PagedArray<RenderGeometryInstance *> &p_instances, const RID &p_albedo_texture, const RID &p_emission_texture, const RID &p_emission_aniso_texture, const RID &p_geom_facing_texture, float p_exposure_normalization) {
	RENDER_TIMESTAMP("Render SDFGI");

	RD::get_singleton()->draw_command_begin_label("Render SDFGI Voxel");

	RenderSceneDataRD scene_data;

	RenderDataRD render_data;
	render_data.scene_data = &scene_data;
	render_data.cluster_size = 1;
	render_data.cluster_max_elements = 32;
	render_data.instances = &p_instances;

	_update_render_base_uniform_set();

	// Indicate pipelines for SDFGI are required.
	global_pipeline_data_required.use_sdfgi = true;

	PassMode pass_mode = PASS_MODE_SDF;
	_fill_render_list(RENDER_LIST_SECONDARY, &render_data, pass_mode);
	render_list[RENDER_LIST_SECONDARY].sort_by_key();
	_fill_instance_data(RENDER_LIST_SECONDARY);

	Vector3 half_size = p_bounds.size * 0.5;
	Vector3 center = p_bounds.position + half_size;

	//print_line("re-render " + p_from + " - " + p_size + " bounds " + p_bounds);
	for (int i = 0; i < 3; i++) {
		scene_state.ubo.sdf_offset[i] = p_from[i];
		scene_state.ubo.sdf_size[i] = p_size[i];
	}

	for (int i = 0; i < 3; i++) {
		Vector3 axis;
		axis[i] = 1.0;
		Vector3 up, right;
		int right_axis = (i + 1) % 3;
		int up_axis = (i + 2) % 3;
		up[up_axis] = 1.0;
		right[right_axis] = 1.0;

		Size2i fb_size;
		fb_size.x = p_size[right_axis];
		fb_size.y = p_size[up_axis];

		scene_data.cam_transform.origin = center + axis * half_size;
		scene_data.cam_transform.basis.set_column(0, right);
		scene_data.cam_transform.basis.set_column(1, up);
		scene_data.cam_transform.basis.set_column(2, axis);

		//print_line("pass: " + itos(i) + " xform " + scene_data.cam_transform);

		float h_size = half_size[right_axis];
		float v_size = half_size[up_axis];
		float d_size = half_size[i] * 2.0;
		scene_data.cam_projection.set_orthogonal(-h_size, h_size, -v_size, v_size, 0, d_size);
		//print_line("pass: " + itos(i) + " cam hsize: " + rtos(h_size) + " vsize: " + rtos(v_size) + " dsize " + rtos(d_size));

		Transform3D to_bounds;
		to_bounds.origin = p_bounds.position;
		to_bounds.basis.scale(p_bounds.size);

		RendererRD::MaterialStorage::store_transform(to_bounds.affine_inverse() * scene_data.cam_transform, scene_state.ubo.sdf_to_bounds);

		scene_data.emissive_exposure_normalization = p_exposure_normalization;
		uint32_t uniform_buffer_index = _setup_environment(&render_data, true, fb_size, fb_size, Color());

		RID rp_uniform_set = _setup_sdfgi_render_pass_uniform_set(p_albedo_texture, p_emission_texture, p_emission_aniso_texture, p_geom_facing_texture, RendererRD::MaterialStorage::get_singleton()->samplers_rd_get_default(), uniform_buffer_index);

		HashMap<Size2i, RID>::Iterator E = sdfgi_framebuffer_size_cache.find(fb_size);
		if (!E) {
			RID fb = RD::get_singleton()->framebuffer_create_empty(fb_size);
			E = sdfgi_framebuffer_size_cache.insert(fb_size, fb);
		}

		RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].element_info.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), true, pass_mode, 0, true, false, rp_uniform_set, false);
		_render_list_with_draw_list(&render_list_params, E->value);
	}

	RD::get_singleton()->draw_command_end_label();
}

void RenderForwardClustered::base_uniforms_changed() {
	if (!render_base_uniform_set.is_null() && RD::get_singleton()->uniform_set_is_valid(render_base_uniform_set)) {
		RD::get_singleton()->free_rid(render_base_uniform_set);
	}
	render_base_uniform_set = RID();
}

void RenderForwardClustered::_update_render_base_uniform_set() {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	if (render_base_uniform_set.is_null() || !RD::get_singleton()->uniform_set_is_valid(render_base_uniform_set) || (lightmap_texture_array_version != light_storage->lightmap_array_get_version())) {
		if (render_base_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(render_base_uniform_set)) {
			RD::get_singleton()->free_rid(render_base_uniform_set);
		}

		lightmap_texture_array_version = light_storage->lightmap_array_get_version();

		Vector<RD::Uniform> uniforms;

		{
			RD::Uniform u;
			u.binding = 2;
			u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
			u.append_id(scene_shader.shadow_sampler);
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 3;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(RendererRD::LightStorage::get_singleton()->get_omni_light_buffer());
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 4;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(RendererRD::LightStorage::get_singleton()->get_spot_light_buffer());
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 5;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(RendererRD::LightStorage::get_singleton()->get_area_light_buffer());
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 6;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(RendererRD::LightStorage::get_singleton()->get_reflection_probe_buffer());
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 7;
			u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
			u.append_id(RendererRD::LightStorage::get_singleton()->get_directional_light_buffer());
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 8;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(scene_state.lightmap_buffer);
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 9;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(scene_state.lightmap_capture_buffer);
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 10;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			RID decal_atlas = RendererRD::TextureStorage::get_singleton()->decal_atlas_get_texture();
			u.append_id(decal_atlas);
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 11;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			RID decal_atlas = RendererRD::TextureStorage::get_singleton()->decal_atlas_get_texture_srgb();
			u.append_id(decal_atlas);
			uniforms.push_back(u);
		}
		{
			RD::Uniform u;
			u.binding = 12;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.append_id(RendererRD::TextureStorage::get_singleton()->get_decal_buffer());
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
			u.binding = 13;
			u.append_id(RendererRD::MaterialStorage::get_singleton()->global_shader_uniforms_get_storage_buffer());
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
			u.binding = 14;
			u.append_id(sdfgi_get_ubo());
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 15;
			u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
			u.append_id(RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CanvasItemTextureFilter::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CanvasItemTextureRepeat::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED));
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 16;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			u.append_id(best_fit_normal.texture);
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 17;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			u.append_id(dfg_lut.texture);
			uniforms.push_back(u);
		}

		{ // Lookup-table for Area Lights - Linearly transformed cosines (LTC)
			if (ltc.lut1_texture.is_null() || ltc.lut2_texture.is_null()) {
				Ref<Image> lut1_image;
				int dimensions = LTC_LUT_DIMENSIONS;
				int lut1_bytes = 4 * dimensions * dimensions;
				size_t lut1_size = lut1_bytes * 4; // float

				Vector<uint8_t> lut1_data;
				lut1_data.resize(lut1_size);

				memcpy(lut1_data.ptrw(), LTC_LUT1, lut1_size);
				lut1_image = Image::create_from_data(dimensions, dimensions, false, Image::FORMAT_RGBAF, lut1_data);

				ltc.lut1_texture = RS::get_singleton()->texture_2d_create(lut1_image);

				int lut2_bytes = 4 * dimensions * dimensions;
				size_t lut2_size = lut2_bytes * 4;

				Ref<Image> lut2_image;
				Vector<uint8_t> lut2_data;
				lut2_data.resize(lut2_size);

				memcpy(lut2_data.ptrw(), LTC_LUT2, lut2_size);
				lut2_image = Image::create_from_data(dimensions, dimensions, false, Image::FORMAT_RGBAF, lut2_data);

				ltc.lut2_texture = RS::get_singleton()->texture_2d_create(lut2_image);
			}
		}

		{
			RD::Uniform u;
			u.binding = 18;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			u.append_id(RendererRD::TextureStorage::get_singleton()->texture_get_rd_texture(ltc.lut1_texture));
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 19;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			u.append_id(RendererRD::TextureStorage::get_singleton()->texture_get_rd_texture(ltc.lut2_texture));
			uniforms.push_back(u);
		}

		{
			RD::Uniform u;
			u.binding = 20;
			u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
			RID area_light_atlas = RendererRD::TextureStorage::get_singleton()->area_light_atlas_get_texture();
			u.append_id(area_light_atlas);
			uniforms.push_back(u);
		}

		render_base_uniform_set = RD::get_singleton()->uniform_set_create(uniforms, scene_shader.default_shader_rd, SCENE_UNIFORM_SET);
	}
}

RID RenderForwardClustered::_setup_render_pass_uniform_set(RenderListType p_render_list, const RenderDataRD *p_render_data, bool p_is_multiview, RID p_radiance_texture, const RendererRD::MaterialStorage::Samplers &p_samplers, uint32_t p_uniform_buffer_index, bool p_use_directional_shadow_atlas) {
	RendererRD::TextureStorage *texture_storage = RendererRD::TextureStorage::get_singleton();
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();

	bool is_multiview = p_is_multiview;

	Ref<RenderSceneBuffersRD> rb; // handy for not having to fully type out p_render_data->render_buffers all the time...
	Ref<RenderBufferDataForwardClustered> rb_data;
	if (p_render_data && p_render_data->render_buffers.is_valid()) {
		rb = p_render_data->render_buffers;
		if (rb->has_custom_data(RB_SCOPE_FORWARD_CLUSTERED)) {
			// Our forward clustered custom data buffer will only be available when we're rendering our normal view.
			// This will not be available when rendering reflection probes.
			rb_data = rb->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);
		}
	}

	//default render buffer and scene state uniform set

	thread_local LocalVector<RD::Uniform> uniforms;
	uniforms.clear();

	{
		RD::Uniform u;
		u.binding = 0;
		u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.append_id(scene_state.uniform_buffers[p_uniform_buffer_index]);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 1;
		u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.append_id(scene_state.implementation_uniform_buffers[p_uniform_buffer_index]);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 2;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC;
		if (scene_state.instance_buffer[p_render_list].get_size(0u) == 0u) {
			// Any buffer will do since it's not used, so just create one.
			// We can't use scene_shader.default_vec4_xform_buffer because it's not dynamic.
			scene_state.instance_buffer[p_render_list].set_storage_size(0u, INSTANCE_DATA_BUFFER_MIN_SIZE * sizeof(SceneState::InstanceData));
			scene_state.instance_buffer[p_render_list].prepare_for_upload();
		}
		RID instance_buffer = scene_state.instance_buffer[p_render_list]._get(0u);
		u.append_id(instance_buffer);
		uniforms.push_back(u);
	}
	{
		RID radiance_texture;
		if (p_radiance_texture.is_valid()) {
			radiance_texture = p_radiance_texture;
		} else {
			radiance_texture = texture_storage->texture_rd_get_default(is_using_radiance_octmap_array() ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		}
		RD::Uniform u;
		u.binding = 3;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		u.append_id(radiance_texture);
		uniforms.push_back(u);
	}
	{
		RID ref_texture = (p_render_data && p_render_data->reflection_atlas.is_valid()) ? light_storage->reflection_atlas_get_texture(p_render_data->reflection_atlas) : RID();
		RD::Uniform u;
		u.binding = 4;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		if (ref_texture.is_valid()) {
			u.append_id(ref_texture);
		} else {
			u.append_id(texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK));
		}
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 5;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture;
		if (p_render_data && p_render_data->shadow_atlas.is_valid()) {
			texture = RendererRD::LightStorage::get_singleton()->shadow_atlas_get_texture(p_render_data->shadow_atlas);
		}
		if (!texture.is_valid()) {
			texture = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
		}
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 6;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		if (p_use_directional_shadow_atlas && RendererRD::LightStorage::get_singleton()->directional_shadow_get_texture().is_valid()) {
			u.append_id(RendererRD::LightStorage::get_singleton()->directional_shadow_get_texture());
		} else {
			u.append_id(texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_DEPTH));
		}
		uniforms.push_back(u);
	}
	{
		Vector<RID> textures;
		textures.resize(scene_state.max_lightmaps * 2);

		RID default_tex = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
		for (uint32_t i = 0; i < scene_state.max_lightmaps * 2; i++) {
			uint32_t current_lightmap_index = i < scene_state.max_lightmaps ? i : i - scene_state.max_lightmaps;

			if (p_render_data && current_lightmap_index < p_render_data->lightmaps->size()) {
				RID base = light_storage->lightmap_instance_get_lightmap((*p_render_data->lightmaps)[current_lightmap_index]);
				RID texture;

				if (i < scene_state.max_lightmaps) {
					// Lightmap
					texture = light_storage->lightmap_get_texture(base);
				} else {
					// Shadowmask
					texture = light_storage->shadowmask_get_texture(base);
				}

				if (texture.is_valid()) {
					RID rd_texture = texture_storage->texture_get_rd_texture(texture);
					textures.write[i] = rd_texture;
					continue;
				}
			}

			textures.write[i] = default_tex;
		}
		RD::Uniform u(RD::UNIFORM_TYPE_TEXTURE, 7, textures);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 8;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID default_tex = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
		for (int i = 0; i < MAX_VOXEL_GI_INSTANCESS; i++) {
			if (p_render_data && i < (int)p_render_data->voxel_gi_instances->size()) {
				RID tex = gi.voxel_gi_instance_get_texture((*p_render_data->voxel_gi_instances)[i]);
				if (!tex.is_valid()) {
					tex = default_tex;
				}
				u.append_id(tex);
			} else {
				u.append_id(default_tex);
			}
		}

		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 9;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		RID cb = (p_render_data && p_render_data->cluster_buffer.is_valid()) ? p_render_data->cluster_buffer : scene_shader.default_vec4_xform_buffer;
		u.append_id(cb);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 10;
		u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
		RID sampler;
		switch (decals_get_filter()) {
			case RSE::DECAL_FILTER_NEAREST: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_NEAREST_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
		}

		u.append_id(sampler);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 11;
		u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
		RID sampler;
		switch (light_projectors_get_filter()) {
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
		}

		u.append_id(sampler);
		uniforms.push_back(u);
	}

	p_samplers.append_uniforms(uniforms, 12);

	{
		RD::Uniform u;
		u.binding = 24;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture;
		if (rb.is_valid() && rb->has_texture(RB_SCOPE_BUFFERS, RB_TEX_BACK_DEPTH)) {
			texture = rb->get_texture(RB_SCOPE_BUFFERS, RB_TEX_BACK_DEPTH);
		} else {
			texture = texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_DEPTH : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
		}
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 25;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID bbt = rb_data.is_valid() ? rb->get_back_buffer_texture() : RID();
		RID texture = bbt.is_valid() ? bbt : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 26;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture = rb_data.is_valid() && rb_data->has_normal_roughness() ? rb_data->get_normal_roughness() : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_NORMAL : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 27;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID aot = rb.is_valid() && rb->has_texture(RB_SCOPE_SSAO, RB_FINAL) ? rb->get_texture(RB_SCOPE_SSAO, RB_FINAL) : RID();
		RID texture = aot.is_valid() ? aot : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 28;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture = rb_data.is_valid() && rb->has_texture(RB_SCOPE_GI, RB_TEX_AMBIENT) ? rb->get_texture(RB_SCOPE_GI, RB_TEX_AMBIENT) : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 29;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture = rb_data.is_valid() && rb->has_texture(RB_SCOPE_GI, RB_TEX_REFLECTION) ? rb->get_texture(RB_SCOPE_GI, RB_TEX_REFLECTION) : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 30;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID t;
		if (rb.is_valid() && rb->has_custom_data(RB_SCOPE_SDFGI)) {
			Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
			t = sdfgi->lightprobe_texture;
		}
		if (t.is_null()) {
			t = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
		}
		u.append_id(t);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 31;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID t;
		if (rb.is_valid() && rb->has_custom_data(RB_SCOPE_SDFGI)) {
			Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
			t = sdfgi->occlusion_texture;
		}
		if (t.is_null()) {
			t = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
		}
		u.append_id(t);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 32;
		u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
		RID voxel_gi;
		if (rb.is_valid() && rb->has_custom_data(RB_SCOPE_GI)) {
			Ref<RendererRD::GI::RenderBuffersGI> rbgi = rb->get_custom_data(RB_SCOPE_GI);
			voxel_gi = rbgi->get_voxel_gi_buffer();
		}
		u.append_id(voxel_gi.is_valid() ? voxel_gi : render_buffers_get_default_voxel_gi_buffer());
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 33;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID vfog;
		if (rb_data.is_valid() && rb->has_custom_data(RB_SCOPE_FOG)) {
			Ref<RendererRD::Fog::VolumetricFog> fog = rb->get_custom_data(RB_SCOPE_FOG);
			vfog = fog->fog_map;
			if (vfog.is_null()) {
				vfog = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
			}
		} else {
			vfog = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
		}
		u.append_id(vfog);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 34;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID ssil = rb.is_valid() && rb->has_texture(RB_SCOPE_SSIL, RB_FINAL) ? rb->get_texture(RB_SCOPE_SSIL, RB_FINAL) : RID();
		RID texture = ssil.is_valid() ? ssil : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 35;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;

		RID ssr;
		if (rb_data.is_valid()) {
			if (rb_data->ss_effects_data.ssr.half_size) {
				if (rb->has_texture(RB_SCOPE_SSR, RB_FINAL)) {
					ssr = rb->get_texture(RB_SCOPE_SSR, RB_FINAL);
				}
			} else {
				if (rb->has_texture(RB_SCOPE_SSR, RB_SSR)) {
					ssr = rb->get_texture(RB_SCOPE_SSR, RB_SSR);
				}
			}
		}

		RID texture = ssr.is_valid() ? ssr : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 36;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;

		RID ssr_mip_level = (rb_data.is_valid() && !rb_data->ss_effects_data.ssr.half_size && rb->has_texture(RB_SCOPE_SSR, RB_MIP_LEVEL)) ? rb->get_texture(RB_SCOPE_SSR, RB_MIP_LEVEL) : RID();
		RID texture = ssr_mip_level.is_valid() ? ssr_mip_level : texture_storage->texture_rd_get_default(is_multiview ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 37;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;

		RID sscs;
		if (rb_data.is_valid()) {
			if (rb->has_texture(RB_SCOPE_SSCS, RB_SSCS)) {
				sscs = rb->get_texture(RB_SCOPE_SSCS, RB_SSCS);
			}
		}

		RID texture = sscs.is_valid() ? sscs : texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK);
		u.append_id(texture);
		uniforms.push_back(u);
	}
#ifdef MODULE_TEXTURE_STREAMING_ENABLED
	{
		RD::Uniform u;
		u.binding = 38;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		RID instance_buffer = TextureStreaming::get_singleton()->feedback_buffer_get_uniform_rid();
		if (instance_buffer.is_null()) {
			instance_buffer = scene_shader.default_material_feedback_buffer;
		}
		u.append_id(instance_buffer);
		uniforms.push_back(u);
	}
#endif // MODULE_TEXTURE_STREAMING_ENABLED

	return UniformSetCacheRD::get_singleton()->get_cache_vec(scene_shader.get_default_shader_rd(is_multiview), RENDER_PASS_UNIFORM_SET, uniforms);
}

RID RenderForwardClustered::_setup_sdfgi_render_pass_uniform_set(RID p_albedo_texture, RID p_emission_texture, RID p_emission_aniso_texture, RID p_geom_facing_texture, const RendererRD::MaterialStorage::Samplers &p_samplers, uint32_t p_uniform_buffer_index) {
	RendererRD::TextureStorage *texture_storage = RendererRD::TextureStorage::get_singleton();
	thread_local LocalVector<RD::Uniform> uniforms;
	uniforms.clear();

	{
		RD::Uniform u;
		u.binding = 0;
		u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.append_id(scene_state.uniform_buffers[p_uniform_buffer_index]);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 1;
		u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER;
		u.append_id(scene_state.implementation_uniform_buffers[p_uniform_buffer_index]);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 2;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC;
		if (scene_state.instance_buffer[RENDER_LIST_SECONDARY].get_size(0u) == 0u) {
			// Any buffer will do since it's not used, so just create one.
			// We can't use scene_shader.default_vec4_xform_buffer because it's not dynamic.
			scene_state.instance_buffer[RENDER_LIST_SECONDARY].set_storage_size(0u, INSTANCE_DATA_BUFFER_MIN_SIZE * sizeof(SceneState::InstanceData));
			scene_state.instance_buffer[RENDER_LIST_SECONDARY].prepare_for_upload();
		}
		RID instance_buffer = scene_state.instance_buffer[RENDER_LIST_SECONDARY]._get(0u);
		u.append_id(instance_buffer);
		uniforms.push_back(u);
	}
	{
		// No radiance texture.
		RID radiance_texture = texture_storage->texture_rd_get_default(is_using_radiance_octmap_array() ? RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
		RD::Uniform u;
		u.binding = 3;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		u.append_id(radiance_texture);
		uniforms.push_back(u);
	}

	{
		// No reflection atlas.
		RID ref_texture = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK);
		RD::Uniform u;
		u.binding = 4;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		u.append_id(ref_texture);
		uniforms.push_back(u);
	}

	{
		// No shadow atlas.
		RD::Uniform u;
		u.binding = 5;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		// No directional shadow atlas.
		RD::Uniform u;
		u.binding = 6;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;
		RID texture = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
		u.append_id(texture);
		uniforms.push_back(u);
	}

	{
		// No Lightmaps
		RD::Uniform u;
		u.binding = 7;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;

		RID default_tex = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
		for (uint32_t i = 0; i < scene_state.max_lightmaps * 2; i++) {
			u.append_id(default_tex);
		}

		uniforms.push_back(u);
	}

	{
		// No VoxelGIs
		RD::Uniform u;
		u.binding = 8;
		u.uniform_type = RD::UNIFORM_TYPE_TEXTURE;

		RID default_tex = texture_storage->texture_rd_get_default(RendererRD::TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
		for (int i = 0; i < MAX_VOXEL_GI_INSTANCESS; i++) {
			u.append_id(default_tex);
		}

		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 9;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		RID cb = scene_shader.default_vec4_xform_buffer;
		u.append_id(cb);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 10;
		u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
		RID sampler;
		switch (decals_get_filter()) {
			case RSE::DECAL_FILTER_NEAREST: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_NEAREST_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
		}

		u.append_id(sampler);
		uniforms.push_back(u);
	}

	{
		RD::Uniform u;
		u.binding = 11;
		u.uniform_type = RD::UNIFORM_TYPE_SAMPLER;
		RID sampler;
		switch (light_projectors_get_filter()) {
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
			case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
				sampler = p_samplers.get_sampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
			} break;
		}

		u.append_id(sampler);
		uniforms.push_back(u);
	}

	p_samplers.append_uniforms(uniforms, 12);

	// actual sdfgi stuff

	{
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
		u.binding = 24;
		u.append_id(p_albedo_texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
		u.binding = 25;
		u.append_id(p_emission_texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
		u.binding = 26;
		u.append_id(p_emission_aniso_texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
		u.binding = 27;
		u.append_id(p_geom_facing_texture);
		uniforms.push_back(u);
	}
	{
		RD::Uniform u;
		u.binding = 38;
		u.uniform_type = RD::UNIFORM_TYPE_STORAGE_BUFFER;
		RID instance_buffer = scene_shader.default_material_feedback_buffer;
		u.append_id(instance_buffer);
		uniforms.push_back(u);
	}

	if (scene_shader.default_shader_sdfgi_rd.is_null()) {
		// The variant for SDF from the default material should only be retrieved when SDFGI is required.
		ERR_FAIL_NULL_V(scene_shader.default_material_shader_ptr, RID());
		scene_shader.enable_advanced_shader_group();
		scene_shader.default_shader_sdfgi_rd = scene_shader.default_material_shader_ptr->get_shader_variant(SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF, 0, true);
		ERR_FAIL_COND_V(scene_shader.default_shader_sdfgi_rd.is_null(), RID());
	}

	return UniformSetCacheRD::get_singleton()->get_cache_vec(scene_shader.default_shader_sdfgi_rd, RENDER_PASS_UNIFORM_SET, uniforms);
}

RID RenderForwardClustered::_render_buffers_get_normal_texture(Ref<RenderSceneBuffersRD> p_render_buffers) {
	Ref<RenderBufferDataForwardClustered> rb_data = p_render_buffers->get_custom_data(RB_SCOPE_FORWARD_CLUSTERED);

	return rb_data->get_normal_roughness();
}

RID RenderForwardClustered::_render_buffers_get_velocity_texture(Ref<RenderSceneBuffersRD> p_render_buffers) {
	return p_render_buffers->get_velocity_buffer(false);
}

void RenderForwardClustered::environment_set_ssao_quality(RSE::EnvironmentSSAOQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_quality < RSE::EnvironmentSSAOQuality::ENV_SSAO_QUALITY_VERY_LOW || p_quality > RSE::EnvironmentSSAOQuality::ENV_SSAO_QUALITY_ULTRA);
	ss_effects->ssao_set_quality(p_quality, p_half_size, p_adaptive_target, p_blur_passes, p_fadeout_from, p_fadeout_to);
}

void RenderForwardClustered::environment_set_ssil_quality(RSE::EnvironmentSSILQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_quality < RSE::EnvironmentSSILQuality::ENV_SSIL_QUALITY_VERY_LOW || p_quality > RSE::EnvironmentSSILQuality::ENV_SSIL_QUALITY_ULTRA);
	ss_effects->ssil_set_quality(p_quality, p_half_size, p_adaptive_target, p_blur_passes, p_fadeout_from, p_fadeout_to);
}

void RenderForwardClustered::environment_set_ssr_half_size(bool p_half_size) {
	ERR_FAIL_NULL(ss_effects);
	ss_effects->ssr_set_half_size(p_half_size);
}

void RenderForwardClustered::environment_set_ssr_roughness_quality(RSE::EnvironmentSSRRoughnessQuality p_quality) {
	WARN_PRINT_ONCE("environment_set_ssr_roughness_quality has been deprecated and no longer does anything.");
}

void RenderForwardClustered::sub_surface_scattering_set_quality(RSE::SubSurfaceScatteringQuality p_quality) {
	ERR_FAIL_NULL(ss_effects);
	ERR_FAIL_COND(p_quality < RSE::SubSurfaceScatteringQuality::SUB_SURFACE_SCATTERING_QUALITY_DISABLED || p_quality > RSE::SubSurfaceScatteringQuality::SUB_SURFACE_SCATTERING_QUALITY_HIGH);
	ss_effects->sss_set_quality(p_quality);
}

void RenderForwardClustered::sub_surface_scattering_set_scale(float p_scale, float p_depth_scale) {
	ERR_FAIL_NULL(ss_effects);
	ss_effects->sss_set_scale(p_scale, p_depth_scale);
}

RenderForwardClustered *RenderForwardClustered::singleton = nullptr;

void RenderForwardClustered::sdfgi_update(const Ref<RenderSceneBuffers> &p_render_buffers, RID p_environment, const Vector3 &p_world_position) {
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	ERR_FAIL_COND(rb.is_null());
	Ref<RendererRD::GI::SDFGI> sdfgi;
	if (rb->has_custom_data(RB_SCOPE_SDFGI)) {
		sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
	}

	bool needs_sdfgi = p_environment.is_valid() && environment_get_sdfgi_enabled(p_environment);
	bool needs_reset = sdfgi.is_valid() ? sdfgi->version != gi.sdfgi_current_version : false;

	if (!needs_sdfgi || needs_reset) {
		if (sdfgi.is_valid()) {
			// delete it
			sdfgi.unref();
			rb->set_custom_data(RB_SCOPE_SDFGI, sdfgi);
		}

		if (!needs_sdfgi) {
			return;
		}
	}

	// Ensure advanced shaders are available if SDFGI is used.
	// Call here as this is the first entry point for SDFGI.
	scene_shader.enable_advanced_shader_group();

	static const uint32_t history_frames_to_converge[RSE::ENV_SDFGI_CONVERGE_MAX] = { 5, 10, 15, 20, 25, 30 };
	uint32_t requested_history_size = history_frames_to_converge[gi.sdfgi_frames_to_converge];

	if (sdfgi.is_valid() && (sdfgi->num_cascades != environment_get_sdfgi_cascades(p_environment) || sdfgi->min_cell_size != environment_get_sdfgi_min_cell_size(p_environment) || requested_history_size != sdfgi->history_size || sdfgi->uses_occlusion != environment_get_sdfgi_use_occlusion(p_environment) || sdfgi->y_scale_mode != environment_get_sdfgi_y_scale(p_environment))) {
		//configuration changed, erase
		sdfgi.unref();
		rb->set_custom_data(RB_SCOPE_SDFGI, sdfgi);
	}

	if (sdfgi.is_null()) {
		// re-create
		sdfgi = gi.create_sdfgi(p_environment, p_world_position, requested_history_size);
		rb->set_custom_data(RB_SCOPE_SDFGI, sdfgi);
	} else {
		//check for updates
		sdfgi->update(p_environment, p_world_position);
	}
}

int RenderForwardClustered::sdfgi_get_pending_region_count(const Ref<RenderSceneBuffers> &p_render_buffers) const {
	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), 0);

	if (!rb->has_custom_data(RB_SCOPE_SDFGI)) {
		return 0;
	}
	Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);

	int dirty_count = 0;
	for (const RendererRD::GI::SDFGI::Cascade &c : sdfgi->cascades) {
		if (c.dirty_regions == RendererRD::GI::SDFGI::Cascade::DIRTY_ALL) {
			dirty_count++;
		} else {
			for (int j = 0; j < 3; j++) {
				if (c.dirty_regions[j] != 0) {
					dirty_count++;
				}
			}
		}
	}

	return dirty_count;
}

AABB RenderForwardClustered::sdfgi_get_pending_region_bounds(const Ref<RenderSceneBuffers> &p_render_buffers, int p_region) const {
	AABB bounds;
	Vector3i from;
	Vector3i size;

	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), AABB());
	Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
	ERR_FAIL_COND_V(sdfgi.is_null(), AABB());

	int c = sdfgi->get_pending_region_data(p_region, from, size, bounds);
	ERR_FAIL_COND_V(c == -1, AABB());
	return bounds;
}

uint32_t RenderForwardClustered::sdfgi_get_pending_region_cascade(const Ref<RenderSceneBuffers> &p_render_buffers, int p_region) const {
	AABB bounds;
	Vector3i from;
	Vector3i size;

	Ref<RenderSceneBuffersRD> rb = p_render_buffers;
	ERR_FAIL_COND_V(rb.is_null(), -1);
	Ref<RendererRD::GI::SDFGI> sdfgi = rb->get_custom_data(RB_SCOPE_SDFGI);
	ERR_FAIL_COND_V(sdfgi.is_null(), -1);

	return sdfgi->get_pending_region_data(p_region, from, size, bounds);
}

void RenderForwardClustered::GeometryInstanceForwardClustered::_mark_dirty() {
	if (dirty_list_element.in_list()) {
		return;
	}

	//clear surface caches
	GeometryInstanceSurfaceDataCache *surf = surface_caches;

	while (surf) {
		GeometryInstanceSurfaceDataCache *next = surf->next;
		RenderForwardClustered::get_singleton()->_gdr_free_surface_id(surf->gdr_surface_id);
		RenderForwardClustered::get_singleton()->geometry_instance_surface_alloc.free(surf);
		surf = next;
	}

	surface_caches = nullptr;

	RenderForwardClustered::get_singleton()->geometry_instance_dirty_list.add(&dirty_list_element);
}

void RenderForwardClustered::_update_global_pipeline_data_requirements_from_project() {
	const int msaa_3d_mode = GLOBAL_GET_CACHED(int, "rendering/anti_aliasing/quality/msaa_3d");
	const bool directional_shadow_16_bits = GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/directional_shadow/16_bits");
	const bool positional_shadow_16_bits = GLOBAL_GET_CACHED(bool, "rendering/lights_and_shadows/positional_shadow/atlas_16_bits");
	global_pipeline_data_required.use_16_bit_shadows = directional_shadow_16_bits || positional_shadow_16_bits;
	global_pipeline_data_required.use_32_bit_shadows = !directional_shadow_16_bits || !positional_shadow_16_bits;
	global_pipeline_data_required.texture_samples = RenderSceneBuffersRD::msaa_to_samples(RenderSceneBuffersRD::get_nearest_supported_msaa_3d(RSE::ViewportMSAA(msaa_3d_mode), _render_buffers_can_be_storage()));
}

void RenderForwardClustered::_update_global_pipeline_data_requirements_from_light_storage() {
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	global_pipeline_data_required.use_shadow_cubemaps = light_storage->get_shadow_cubemaps_used();
	global_pipeline_data_required.use_shadow_dual_paraboloid = light_storage->get_shadow_dual_paraboloid_used();
}

void RenderForwardClustered::_geometry_instance_add_surface_with_material(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, SceneShaderForwardClustered::MaterialData *p_material, uint32_t p_material_id, uint32_t p_shader_id, RID p_mesh) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint32_t flags = 0;

	if (p_material->shader_data->uses_sss) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SUBSURFACE_SCATTERING;
		global_surface_data.sss_used = true;
	}

	if (p_material->shader_data->uses_screen_texture) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SCREEN_TEXTURE;
		global_surface_data.screen_texture_used = true;
	}

	if (p_material->shader_data->uses_depth_texture) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_DEPTH_TEXTURE;
		global_surface_data.depth_texture_used = true;
	}

	if (p_material->shader_data->uses_normal_texture) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_NORMAL_TEXTURE;
		global_surface_data.normal_texture_used = true;
	}

	if (ginstance->data->cast_double_sided_shadows) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS;
	}

	if (p_material->shader_data->stencil_enabled) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_STENCIL;
	}

	if (p_material->shader_data->uses_alpha_pass()) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA;
		if (p_material->shader_data->uses_depth_in_alpha_pass()) {
			flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH;
			flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW;
		}
	} else {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE;
		flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH;
		flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW;
	}

	if (p_material->shader_data->uses_particle_trails) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_PARTICLE_TRAILS;
	}

	if (p_material->shader_data->is_animated()) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_MOTION_VECTOR;
	}

	if (p_material->shader_data->stencil_enabled) {
		if (p_material->shader_data->stencil_flags & SceneShaderForwardClustered::ShaderData::STENCIL_FLAG_READ) {
			// Stencil materials which read from the stencil buffer must be in the alpha pass.
			// This is critical to preserve compatibility once we'll have the compositor.
			if (!(flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
				String shader_path = p_material->shader_data->path.is_empty() ? "" : "(" + p_material->shader_data->path + ")";
				ERR_PRINT_ED(vformat("Attempting to use a shader %s that reads stencil but is not in the alpha queue. Ensure the material uses alpha blending or has depth_draw disabled or depth_test disabled.", shader_path));
			}
		}
	}

	SceneShaderForwardClustered::MaterialData *material_shadow = nullptr;
	void *surface_shadow = nullptr;
	if (p_material->shader_data->uses_shared_shadow_material()) {
		flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SHARED_SHADOW_MATERIAL;
		material_shadow = static_cast<SceneShaderForwardClustered::MaterialData *>(RendererRD::MaterialStorage::get_singleton()->material_get_data(scene_shader.default_material, RendererRD::MaterialStorage::SHADER_TYPE_3D));

		RID shadow_mesh = mesh_storage->mesh_get_shadow_mesh(p_mesh);
		if (shadow_mesh.is_valid()) {
			surface_shadow = mesh_storage->mesh_get_surface(shadow_mesh, p_surface);
		}
	} else {
		material_shadow = p_material;
	}

	GeometryInstanceSurfaceDataCache *sdcache = geometry_instance_surface_alloc.alloc();

	sdcache->flags = flags;

	sdcache->shader = p_material->shader_data;
	sdcache->material = p_material;
	sdcache->material_uniform_set = p_material->uniform_set;
	sdcache->surface = mesh_storage->mesh_get_surface(p_mesh, p_surface);
	sdcache->primitive = mesh_storage->mesh_surface_get_primitive(sdcache->surface);
	sdcache->surface_index = p_surface;

	if (ginstance->data->dirty_dependencies) {
		RSG::utilities->base_update_dependency(p_mesh, &ginstance->data->dependency_tracker);
	}

	//shadow
	sdcache->shader_shadow = material_shadow->shader_data;
	sdcache->material_uniform_set_shadow = material_shadow->uniform_set;

	sdcache->surface_shadow = surface_shadow ? surface_shadow : sdcache->surface;

	sdcache->owner = ginstance;

	sdcache->next = ginstance->surface_caches;
	ginstance->surface_caches = sdcache;

	//sortkey

	sdcache->sort.sort_key1 = 0;
	sdcache->sort.sort_key2 = 0;

	sdcache->sort.surface_index = p_surface;
	sdcache->sort.material_id_hi = (p_material_id & 0xFF000000) >> 24;
	sdcache->sort.material_id_lo = (p_material_id & 0x00FFFFFF);
	sdcache->sort.shader_id = p_shader_id;
	sdcache->sort.geometry_id = p_mesh.get_local_index(); //only meshes can repeat anyway
	sdcache->sort.uses_forward_gi = ginstance->can_sdfgi;
	sdcache->sort.priority = p_material->priority;
	sdcache->sort.uses_projector = ginstance->using_projectors;
	sdcache->sort.uses_softshadow = ginstance->using_softshadows;

	uint64_t format = RendererRD::MeshStorage::get_singleton()->mesh_surface_get_format(sdcache->surface);
	sdcache->uses_compressed_attributes = (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) != 0;
	if (sdcache->uses_compressed_attributes) {
		sdcache->compressed_aabb = RendererRD::MeshStorage::get_singleton()->mesh_surface_get_aabb(sdcache->surface);
		sdcache->compressed_uv_scale = RendererRD::MeshStorage::get_singleton()->mesh_surface_get_uv_scale(sdcache->surface);
	}
	if (p_material->shader_data->uses_tangent && !p_material->shader_data->writes_tangent && !(format & RSE::ARRAY_FORMAT_TANGENT)) {
		String shader_path = p_material->shader_data->path.is_empty() ? "" : "(" + p_material->shader_data->path + ")";
		String mesh_path = mesh_storage->mesh_get_path(p_mesh).is_empty() ? "" : "(" + mesh_storage->mesh_get_path(p_mesh) + ")";
		WARN_PRINT_ED(vformat("Attempting to use a shader %s that requires tangents with a mesh %s that doesn't contain tangents. Ensure that meshes are imported with the 'ensure_tangents' option. If creating your own meshes, add an `ARRAY_TANGENT` array (when using ArrayMesh) or call `generate_tangents()` (when using SurfaceTool).", shader_path, mesh_path));
	}

#if PRELOAD_PIPELINES_ON_SURFACE_CACHE_CONSTRUCTION
	if (!sdcache->compilation_dirty_element.in_list()) {
		geometry_surface_compilation_dirty_list.add(&sdcache->compilation_dirty_element);
	}

	if (!sdcache->compilation_all_element.in_list()) {
		geometry_surface_compilation_all_list.add(&sdcache->compilation_all_element);
	}
#endif
}

void RenderForwardClustered::_geometry_instance_add_surface_with_material_chain(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, SceneShaderForwardClustered::MaterialData *p_material, RID p_mat_src, RID p_mesh) {
	SceneShaderForwardClustered::MaterialData *material = p_material;
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();

	_geometry_instance_add_surface_with_material(ginstance, p_surface, material, p_mat_src.get_local_index(), material_storage->material_get_shader_id(p_mat_src), p_mesh);

	while (material->next_pass.is_valid()) {
		RID next_pass = material->next_pass;
		material = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(next_pass, RendererRD::MaterialStorage::SHADER_TYPE_3D));
		if (!material || !material->shader_data->is_valid()) {
			break;
		}
		if (ginstance->data->dirty_dependencies) {
			material_storage->material_update_dependency(next_pass, &ginstance->data->dependency_tracker);
		}
		_geometry_instance_add_surface_with_material(ginstance, p_surface, material, next_pass.get_local_index(), material_storage->material_get_shader_id(next_pass), p_mesh);
	}
}

void RenderForwardClustered::_geometry_instance_add_surface(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, RID p_material, RID p_mesh) {
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	RID m_src;

	m_src = ginstance->data->material_override.is_valid() ? ginstance->data->material_override : p_material;

	SceneShaderForwardClustered::MaterialData *material = nullptr;

	if (m_src.is_valid()) {
		material = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(m_src, RendererRD::MaterialStorage::SHADER_TYPE_3D));
		if (!material || !material->shader_data->is_valid()) {
			material = nullptr;
		}
	}

	if (material) {
		if (ginstance->data->dirty_dependencies) {
			material_storage->material_update_dependency(m_src, &ginstance->data->dependency_tracker);
		}
	} else {
		material = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(scene_shader.default_material, RendererRD::MaterialStorage::SHADER_TYPE_3D));
		m_src = scene_shader.default_material;
	}

	ERR_FAIL_NULL(material);

	_geometry_instance_add_surface_with_material_chain(ginstance, p_surface, material, m_src, p_mesh);

	if (ginstance->data->material_overlay.is_valid()) {
		m_src = ginstance->data->material_overlay;

		material = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(m_src, RendererRD::MaterialStorage::SHADER_TYPE_3D));
		if (material && material->shader_data->is_valid()) {
			if (ginstance->data->dirty_dependencies) {
				material_storage->material_update_dependency(m_src, &ginstance->data->dependency_tracker);
			}

			_geometry_instance_add_surface_with_material_chain(ginstance, p_surface, material, m_src, p_mesh);
		}
	}
}

void RenderForwardClustered::_geometry_instance_update(RenderGeometryInstance *p_geometry_instance) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	RendererRD::ParticlesStorage *particles_storage = RendererRD::ParticlesStorage::get_singleton();
	GeometryInstanceForwardClustered *ginstance = static_cast<GeometryInstanceForwardClustered *>(p_geometry_instance);
	gdr_render_state_generation++;

	if (ginstance->data->dirty_dependencies) {
		ginstance->data->dependency_tracker.update_begin();
	}

	//add geometry for drawing
	switch (ginstance->data->base_type) {
		case RSE::INSTANCE_MESH: {
			const RID *materials = nullptr;
			uint32_t surface_count;
			RID mesh = ginstance->data->base;

			materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
			if (materials) {
				//if no materials, no surfaces.
				const RID *inst_materials = ginstance->data->surface_materials.ptr();
				uint32_t surf_mat_count = ginstance->data->surface_materials.size();

				for (uint32_t j = 0; j < surface_count; j++) {
					RID material = (j < surf_mat_count && inst_materials[j].is_valid()) ? inst_materials[j] : materials[j];
					_geometry_instance_add_surface(ginstance, j, material, mesh);
				}
			}

			ginstance->instance_count = 1;

		} break;

		case RSE::INSTANCE_MULTIMESH: {
			RID mesh = mesh_storage->multimesh_get_mesh(ginstance->data->base);
			if (mesh.is_valid()) {
				const RID *materials = nullptr;
				uint32_t surface_count;

				materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
				if (materials) {
					for (uint32_t j = 0; j < surface_count; j++) {
						_geometry_instance_add_surface(ginstance, j, materials[j], mesh);
					}
				}

				ginstance->instance_count = mesh_storage->multimesh_get_instances_to_draw(ginstance->data->base);
			}

		} break;
#if 0
		case RSE::INSTANCE_IMMEDIATE: {
			RasterizerStorageGLES3::Immediate *immediate = storage->immediate_owner.get_or_null(inst->base);
			ERR_CONTINUE(!immediate);

			_add_geometry(immediate, inst, nullptr, -1, p_depth_pass, p_shadow_pass);

		} break;
#endif
		case RSE::INSTANCE_PARTICLES: {
			int draw_passes = particles_storage->particles_get_draw_passes(ginstance->data->base);

			for (int j = 0; j < draw_passes; j++) {
				RID mesh = particles_storage->particles_get_draw_pass_mesh(ginstance->data->base, j);
				if (!mesh.is_valid()) {
					continue;
				}

				const RID *materials = nullptr;
				uint32_t surface_count;

				materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
				if (materials) {
					for (uint32_t k = 0; k < surface_count; k++) {
						_geometry_instance_add_surface(ginstance, k, materials[k], mesh);
					}
				}
			}

			ginstance->instance_count = particles_storage->particles_get_amount(ginstance->data->base, ginstance->trail_steps);

		} break;

		default: {
		}
	}

	//Fill push constant

	ginstance->base_flags = 0;

	bool store_transform = true;
	if (ginstance->data->base_type == RSE::INSTANCE_MULTIMESH) {
		ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH;

		if (mesh_storage->multimesh_get_transform_format(ginstance->data->base) == RSE::MULTIMESH_TRANSFORM_2D) {
			ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D;
		}
		if (mesh_storage->multimesh_uses_colors(ginstance->data->base)) {
			ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR;
		}
		if (mesh_storage->multimesh_uses_custom_data(ginstance->data->base)) {
			ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA;
		}
		if (mesh_storage->multimesh_uses_indirect(ginstance->data->base)) {
			ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT;
		}

		ginstance->transforms_uniform_set = mesh_storage->multimesh_get_3d_uniform_set(ginstance->data->base, scene_shader.default_shader_rd, TRANSFORMS_UNIFORM_SET);

	} else if (ginstance->data->base_type == RSE::INSTANCE_PARTICLES) {
		ginstance->base_flags |= INSTANCE_DATA_FLAG_PARTICLES;
		ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH;

		ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR;
		ginstance->base_flags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA;

		//for particles, stride is the trail size
		ginstance->base_flags |= (ginstance->trail_steps << INSTANCE_DATA_FLAGS_PARTICLE_TRAIL_SHIFT);

		if (!particles_storage->particles_is_using_local_coords(ginstance->data->base)) {
			store_transform = false;
		}
		if (particles_storage->particles_get_frame_counter(ginstance->data->base) == 0) {
			// Particles haven't been cleared or updated, update once now to ensure they are ready to render.
			particles_storage->update_particles();
		}

		ginstance->transforms_uniform_set = particles_storage->particles_get_instance_buffer_uniform_set(ginstance->data->base, scene_shader.default_shader_rd, TRANSFORMS_UNIFORM_SET);

		if (ginstance->data->dirty_dependencies) {
			particles_storage->particles_update_dependency(ginstance->data->base, &ginstance->data->dependency_tracker);
		}
	} else if (ginstance->data->base_type == RSE::INSTANCE_MESH) {
		if (mesh_storage->skeleton_is_valid(ginstance->data->skeleton)) {
			ginstance->transforms_uniform_set = mesh_storage->skeleton_get_3d_uniform_set(ginstance->data->skeleton, scene_shader.default_shader_rd, TRANSFORMS_UNIFORM_SET);
			ginstance->skeleton_uniform_set_generation = mesh_storage->get_skeleton_atlas_buffer_generation();
			if (ginstance->data->dirty_dependencies) {
				mesh_storage->skeleton_update_dependency(ginstance->data->skeleton, &ginstance->data->dependency_tracker);
			}
		} else {
			ginstance->transforms_uniform_set = RID();
			ginstance->skeleton_uniform_set_generation = 0;
		}
	}

	ginstance->store_transform_cache = store_transform;
	ginstance->can_sdfgi = false;

	if (!RendererRD::LightStorage::get_singleton()->lightmap_instance_is_valid(ginstance->lightmap_instance)) {
		if (ginstance->voxel_gi_instances[0].is_null() && (ginstance->data->use_baked_light || ginstance->data->use_dynamic_gi)) {
			ginstance->can_sdfgi = true;
		}
	}

	if (ginstance->data->dirty_dependencies) {
		ginstance->data->dependency_tracker.update_end();
		ginstance->data->dirty_dependencies = false;
	}

	ginstance->dirty_list_element.remove_from_list();
	if (ginstance->gdr_instance_id != UINT32_MAX) {
		_gdr_mark_instance_dirty(ginstance);
	}
}

static RD::FramebufferFormatID _get_color_framebuffer_format_for_pipeline(RD::DataFormat p_color_format, bool p_can_be_storage, RD::TextureSamples p_samples, bool p_specular, bool p_velocity, uint32_t p_view_count) {
	const bool multisampling = p_samples > RD::TEXTURE_SAMPLES_1;
	RD::AttachmentFormat attachment;
	attachment.samples = p_samples;

	RD::AttachmentFormat unused_attachment;
	unused_attachment.usage_flags = RD::AttachmentFormat::UNUSED_ATTACHMENT;

	thread_local Vector<RD::AttachmentFormat> attachments;
	attachments.clear();

	// Color attachment.
	attachment.format = p_color_format;
	attachment.usage_flags = RenderSceneBuffersRD::get_color_usage_bits(false, multisampling, p_can_be_storage);
	attachments.push_back(attachment);

	if (p_specular) {
		attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::get_specular_format();
		attachment.usage_flags = RenderForwardClustered::RenderBufferDataForwardClustered::get_specular_usage_bits(false, multisampling, p_can_be_storage);
		attachments.push_back(attachment);
	} else {
		attachments.push_back(unused_attachment);
	}

	if (p_velocity) {
		attachment.format = RenderSceneBuffersRD::get_velocity_format();
		attachment.usage_flags = RenderSceneBuffersRD::get_velocity_usage_bits(false, multisampling, p_can_be_storage);
		attachments.push_back(attachment);
	} else {
		attachments.push_back(unused_attachment);
	}

	// Depth attachment.
	attachment.format = RenderSceneBuffersRD::get_depth_format(false, multisampling, p_can_be_storage);
	attachment.usage_flags = RenderSceneBuffersRD::get_depth_usage_bits(false, multisampling, p_can_be_storage);
	attachments.push_back(attachment);

	thread_local Vector<RD::FramebufferPass> passes;
	passes.resize(1);
	passes.ptrw()[0].color_attachments.resize(attachments.size() - 1);

	int *color_attachments = passes.ptrw()[0].color_attachments.ptrw();
	for (int64_t i = 0; i < attachments.size() - 1; i++) {
		color_attachments[i] = (attachments[i].usage_flags == RD::AttachmentFormat::UNUSED_ATTACHMENT) ? RD::ATTACHMENT_UNUSED : i;
	}

	passes.ptrw()[0].depth_attachment = attachments.size() - 1;

	return RD::get_singleton()->framebuffer_format_create_multipass(attachments, passes, p_view_count);
}

static RD::FramebufferFormatID _get_reflection_probe_color_framebuffer_format_for_pipeline(bool p_storage) {
	RD::AttachmentFormat attachment;
	thread_local Vector<RD::AttachmentFormat> attachments;
	attachments.clear();

	attachment.format = RendererRD::LightStorage::get_reflection_probe_color_format();
	attachment.usage_flags = RendererRD::LightStorage::get_reflection_probe_color_usage_bits(p_storage);
	attachments.push_back(attachment);

	attachment.format = RendererRD::LightStorage::get_reflection_probe_depth_format();
	attachment.usage_flags = RendererRD::LightStorage::get_reflection_probe_depth_usage_bits();
	attachments.push_back(attachment);

	return RD::get_singleton()->framebuffer_format_create(attachments);
}

static RD::FramebufferFormatID _get_depth_framebuffer_format_for_pipeline(bool p_can_be_storage, RD::TextureSamples p_samples, bool p_normal_roughness, bool p_voxelgi) {
	const bool multisampling = p_samples > RD::TEXTURE_SAMPLES_1;
	RD::AttachmentFormat attachment;
	attachment.samples = p_samples;

	thread_local LocalVector<RD::AttachmentFormat> attachments;
	attachments.clear();

	attachment.format = RenderSceneBuffersRD::get_depth_format(false, multisampling, p_can_be_storage);
	attachment.usage_flags = RenderSceneBuffersRD::get_depth_usage_bits(false, multisampling, p_can_be_storage);
	attachments.push_back(attachment);

	if (p_normal_roughness) {
		attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::get_normal_roughness_format();
		attachment.usage_flags = RenderForwardClustered::RenderBufferDataForwardClustered::get_normal_roughness_usage_bits(false, multisampling, p_can_be_storage);
		attachments.push_back(attachment);
	}

	if (p_voxelgi) {
		attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::get_voxelgi_format();
		attachment.usage_flags = RenderForwardClustered::RenderBufferDataForwardClustered::get_voxelgi_usage_bits(false, multisampling, p_can_be_storage);
		attachments.push_back(attachment);
	}

	thread_local Vector<RD::FramebufferPass> passes;
	passes.resize(1);
	passes.ptrw()[0].color_attachments.resize(attachments.size() - 1);

	int *color_attachments = passes.ptrw()[0].color_attachments.ptrw();
	for (int64_t i = 1; i < attachments.size(); i++) {
		color_attachments[i - 1] = (attachments[i].usage_flags == RD::AttachmentFormat::UNUSED_ATTACHMENT) ? RD::ATTACHMENT_UNUSED : i;
	}

	passes.ptrw()[0].depth_attachment = 0;

	return RD::get_singleton()->framebuffer_format_create_multipass(Vector<RD::AttachmentFormat>(attachments), passes);
}

static RD::FramebufferFormatID _get_shadow_cubemap_framebuffer_format_for_pipeline() {
	thread_local LocalVector<RD::AttachmentFormat> attachments;
	attachments.clear();

	RD::AttachmentFormat attachment;
	attachment.format = RendererRD::LightStorage::get_cubemap_depth_format();
	attachment.usage_flags = RendererRD::LightStorage::get_cubemap_depth_usage_bits();
	attachments.push_back(attachment);

	return RD::get_singleton()->framebuffer_format_create(Vector<RD::AttachmentFormat>(attachments));
}

static RD::FramebufferFormatID _get_shadow_atlas_framebuffer_format_for_pipeline(bool p_use_16_bits) {
	thread_local LocalVector<RD::AttachmentFormat> attachments;
	attachments.clear();

	RD::AttachmentFormat attachment;
	attachment.format = RendererRD::LightStorage::get_shadow_atlas_depth_format(p_use_16_bits);
	attachment.usage_flags = RendererRD::LightStorage::get_shadow_atlas_depth_usage_bits();
	attachments.push_back(attachment);

	return RD::get_singleton()->framebuffer_format_create(Vector<RD::AttachmentFormat>(attachments));
}

static RD::FramebufferFormatID _get_reflection_probe_depth_framebuffer_format_for_pipeline() {
	thread_local LocalVector<RD::AttachmentFormat> attachments;
	attachments.clear();

	RD::AttachmentFormat attachment;
	attachment.format = RendererRD::LightStorage::get_reflection_probe_depth_format();
	attachment.usage_flags = RendererRD::LightStorage::get_reflection_probe_depth_usage_bits();
	attachments.push_back(attachment);

	return RD::get_singleton()->framebuffer_format_create(Vector<RD::AttachmentFormat>(attachments));
}

void RenderForwardClustered::_mesh_compile_pipeline_for_surface(SceneShaderForwardClustered::ShaderData *p_shader, void *p_mesh_surface, bool p_ubershader, bool p_instanced_surface, RSE::PipelineSource p_source, SceneShaderForwardClustered::ShaderData::PipelineKey &r_pipeline_key, Vector<ShaderPipelinePair> *r_pipeline_pairs) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	uint64_t input_mask = p_shader->get_vertex_input_mask(r_pipeline_key.version, r_pipeline_key.color_pass_flags, p_ubershader);
	bool pipeline_motion_vectors = r_pipeline_key.color_pass_flags & SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
	bool emulate_point_size = p_shader->uses_point_size && scene_shader.emulate_point_size;
	r_pipeline_key.vertex_format_id = mesh_storage->mesh_surface_get_vertex_format(p_mesh_surface, input_mask, p_instanced_surface, pipeline_motion_vectors, emulate_point_size);
	r_pipeline_key.ubershader = p_ubershader;

	p_shader->pipeline_hash_map.compile_pipeline(r_pipeline_key, r_pipeline_key.hash(), p_source, p_ubershader);

	if (r_pipeline_pairs != nullptr) {
		r_pipeline_pairs->push_back({ p_shader, r_pipeline_key });
	}
}

void RenderForwardClustered::_mesh_compile_pipelines_for_surface(const SurfacePipelineData &p_surface, const GlobalPipelineData &p_global, RSE::PipelineSource p_source, Vector<ShaderPipelinePair> *r_pipeline_pairs) {
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	bool octmap_use_storage = !copy_effects->get_raster_effects().has_flag(RendererRD::CopyEffects::RASTER_EFFECT_OCTMAP);

	// Retrieve from the scene shader which groups are currently enabled.
	const bool multiview_enabled = p_global.use_multiview && scene_shader.is_multiview_shader_group_enabled();
	const RD::DataFormat buffers_color_format = _render_buffers_get_preferred_color_format();
	const bool buffers_can_be_storage = _render_buffers_can_be_storage();

	// Set the attributes common to all pipelines.
	SceneShaderForwardClustered::ShaderData::PipelineKey pipeline_key;
	pipeline_key.cull_mode = RD::POLYGON_CULL_DISABLED;
	pipeline_key.primitive_type = mesh_storage->mesh_surface_get_primitive(p_surface.mesh_surface);
	pipeline_key.wireframe = false;

	// Grab the shader and surface used for most passes.
	const uint32_t multiview_iterations = multiview_enabled ? 2 : 1;
	const uint32_t lightmap_iterations = p_global.use_lightmaps && p_surface.can_use_lightmap ? 2 : 1;
	const uint32_t alpha_iterations = p_surface.uses_transparent ? 2 : 1;
	for (uint32_t multiview = 0; multiview < multiview_iterations; multiview++) {
		for (uint32_t lightmap = 0; lightmap < lightmap_iterations; lightmap++) {
			for (uint32_t alpha = p_surface.uses_opaque ? 0 : 1; alpha < alpha_iterations; alpha++) {
				// Generate all the possible variants used during the color pass.
				pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_COLOR_PASS;
				pipeline_key.color_pass_flags = 0;

				if (lightmap) {
					pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_LIGHTMAP;
				}

				if (alpha) {
					pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
				}

				if (multiview) {
					pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MULTIVIEW;
				} else if (p_global.use_reflection_probes) {
					// Reflection probe can't be rendered in multiview.
					pipeline_key.framebuffer_format_id = _get_reflection_probe_color_framebuffer_format_for_pipeline(octmap_use_storage);
					_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
				}

				// View count is assumed to be 2 as the configuration is dependent on the viewport. It's likely a safe assumption for stereo rendering.
				uint32_t view_count = multiview ? 2 : 1;
				pipeline_key.framebuffer_format_id = _get_color_framebuffer_format_for_pipeline(buffers_color_format, buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), false, false, view_count);
				_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);

				// Generate all the possible variants used during the advanced color passes.
				const uint32_t separate_specular_iterations = p_global.use_separate_specular ? 2 : 1;
				const uint32_t motion_vectors_iterations = p_global.use_motion_vectors ? 2 : 1;
				uint32_t base_color_pass_flags = pipeline_key.color_pass_flags;
				for (uint32_t separate_specular = 0; separate_specular < separate_specular_iterations; separate_specular++) {
					for (uint32_t motion_vectors = 0; motion_vectors < motion_vectors_iterations; motion_vectors++) {
						if (!separate_specular && !motion_vectors) {
							// This case was already generated.
							continue;
						}

						pipeline_key.color_pass_flags = base_color_pass_flags;

						if (separate_specular) {
							pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR;
						}

						if (motion_vectors) {
							pipeline_key.color_pass_flags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
						}

						pipeline_key.framebuffer_format_id = _get_color_framebuffer_format_for_pipeline(buffers_color_format, buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), separate_specular, motion_vectors, view_count);
						_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
					}
				}
			}
		}
	}

	if (!p_surface.uses_depth) {
		return;
	}

	// Generate the depth pipelines if the material supports depth or it must be part of the shadow pass.
	pipeline_key.color_pass_flags = 0;

	if (p_global.use_normal_and_roughness) {
		// A lot of different effects rely on normal and roughness being written to during the depth pass.
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS;
		pipeline_key.framebuffer_format_id = _get_depth_framebuffer_format_for_pipeline(buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), true, false);
		_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}

	if (p_global.use_voxelgi) {
		// Depth pass with VoxelGI support.
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI;
		pipeline_key.framebuffer_format_id = _get_depth_framebuffer_format_for_pipeline(buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), true, true);
		_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}

	if (p_global.use_sdfgi) {
		// Depth pass with SDFGI support.
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF;
		pipeline_key.framebuffer_format_id = _get_depth_framebuffer_format_for_pipeline(buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), false, false);
		_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);

		// Depth pass with SDFGI support for an empty framebuffer.
		pipeline_key.framebuffer_format_id = RD::get_singleton()->framebuffer_format_create_empty();
		_mesh_compile_pipeline_for_surface(p_surface.shader, p_surface.mesh_surface, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}

	// The dedicated depth passes use a different version of the surface and the shader.
	pipeline_key.primitive_type = mesh_storage->mesh_surface_get_primitive(p_surface.mesh_surface_shadow);
	pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
	pipeline_key.framebuffer_format_id = _get_depth_framebuffer_format_for_pipeline(buffers_can_be_storage, RD::TextureSamples(p_global.texture_samples), false, false);
	_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);

	if (p_global.use_shadow_dual_paraboloid) {
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
		_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}

	if (p_global.use_shadow_cubemaps) {
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
		pipeline_key.framebuffer_format_id = _get_shadow_cubemap_framebuffer_format_for_pipeline();
		_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}

	// Atlas shadowmaps (omni lights) can be in both 16-bit and 32-bit versions.
	const uint32_t use_16_bits_start = p_global.use_32_bit_shadows ? 0 : 1;
	const uint32_t use_16_bits_iterations = p_global.use_16_bit_shadows ? 2 : 1;
	for (uint32_t use_16_bits = use_16_bits_start; use_16_bits < use_16_bits_iterations; use_16_bits++) {
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
		pipeline_key.framebuffer_format_id = _get_shadow_atlas_framebuffer_format_for_pipeline(use_16_bits);
		_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);

		if (p_global.use_shadow_dual_paraboloid) {
			pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
			_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
		}
	}

	if (p_global.use_reflection_probes) {
		// Depth pass for reflection probes. Normally this will be redundant as the format is the exact same as the shadow cubemap.
		pipeline_key.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
		pipeline_key.framebuffer_format_id = _get_reflection_probe_depth_framebuffer_format_for_pipeline();
		_mesh_compile_pipeline_for_surface(p_surface.shader_shadow, p_surface.mesh_surface_shadow, true, p_surface.instanced, p_source, pipeline_key, r_pipeline_pairs);
	}
}

void RenderForwardClustered::_mesh_generate_all_pipelines_for_surface_cache(GeometryInstanceSurfaceDataCache *p_surface_cache, const GlobalPipelineData &p_global) {
	bool uses_alpha_pass = (p_surface_cache->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA) != 0;
	float multiplied_fade_alpha = p_surface_cache->owner->force_alpha * p_surface_cache->owner->parent_fade_alpha;
	bool uses_fade = (multiplied_fade_alpha < FADE_ALPHA_PASS_THRESHOLD) || p_surface_cache->owner->fade_near || p_surface_cache->owner->fade_far;
	SurfacePipelineData surface;
	surface.mesh_surface = p_surface_cache->surface;
	surface.mesh_surface_shadow = p_surface_cache->surface_shadow;
	surface.shader = p_surface_cache->shader;
	surface.shader_shadow = p_surface_cache->shader_shadow;
	surface.instanced = p_surface_cache->owner->mesh_instance.is_valid();
	surface.uses_opaque = !uses_alpha_pass;
	surface.uses_transparent = uses_alpha_pass || uses_fade;
	surface.uses_depth = (p_surface_cache->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH | GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE | GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) != 0;
	surface.can_use_lightmap = p_surface_cache->owner->lightmap_instance.is_valid() || p_surface_cache->owner->lightmap_sh;
	_mesh_compile_pipelines_for_surface(surface, p_global, RSE::PIPELINE_SOURCE_SURFACE);
}

void RenderForwardClustered::_update_dirty_geometry_instances() {
	GodotProfileZone("RenderForwardClustered::_update_dirty_geometry_instances");
	while (geometry_instance_dirty_list.first()) {
		_geometry_instance_update(geometry_instance_dirty_list.first()->self());
	}

	_update_dirty_geometry_pipelines();
}

void RenderForwardClustered::_update_dirty_geometry_pipelines() {
	if (global_pipeline_data_required.key != global_pipeline_data_compiled.key) {
		// Go through the entire list of surfaces and compile pipelines for everything again.
		for (GeometryInstanceSurfaceDataCache &surface_cache : geometry_surface_compilation_all_list) {
			_mesh_generate_all_pipelines_for_surface_cache(&surface_cache, global_pipeline_data_required);

			if (surface_cache.compilation_dirty_element.in_list()) {
				// Remove any elements from the dirty list as they don't need to be processed again.
				geometry_surface_compilation_dirty_list.remove(&surface_cache.compilation_dirty_element);
			}
		}

		global_pipeline_data_compiled.key = global_pipeline_data_required.key;
	} else {
		// Compile pipelines only for the dirty list.
		if (!geometry_surface_compilation_dirty_list.first()) {
			return;
		}

		while (geometry_surface_compilation_dirty_list.first() != nullptr) {
			GeometryInstanceSurfaceDataCache *surface_cache = geometry_surface_compilation_dirty_list.first()->self();
			_mesh_generate_all_pipelines_for_surface_cache(surface_cache, global_pipeline_data_compiled);
			surface_cache->compilation_dirty_element.remove_from_list();
		}
	}
}

void RenderForwardClustered::_geometry_instance_dependency_changed(Dependency::DependencyChangedNotification p_notification, DependencyTracker *p_tracker) {
	switch (p_notification) {
		case Dependency::DEPENDENCY_CHANGED_MATERIAL:
		case Dependency::DEPENDENCY_CHANGED_MESH:
		case Dependency::DEPENDENCY_CHANGED_PARTICLES:
		case Dependency::DEPENDENCY_CHANGED_PARTICLES_INSTANCES:
		case Dependency::DEPENDENCY_CHANGED_MULTIMESH:
		case Dependency::DEPENDENCY_CHANGED_SKELETON_DATA: {
			static_cast<RenderGeometryInstance *>(p_tracker->userdata)->_mark_dirty();
			static_cast<GeometryInstanceForwardClustered *>(p_tracker->userdata)->data->dirty_dependencies = true;
		} break;
		case Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES: {
			GeometryInstanceForwardClustered *ginstance = static_cast<GeometryInstanceForwardClustered *>(p_tracker->userdata);
			if (ginstance->data->base_type == RSE::INSTANCE_MULTIMESH) {
				const int new_instance_count = RendererRD::MeshStorage::get_singleton()->multimesh_get_instances_to_draw(ginstance->data->base);
				if (new_instance_count != ginstance->instance_count) {
					// The persistent GDR command stream caches the MultiMesh
					// draw instance count. Invalidate the layout/command caches
					// so an active-count change (LOD transition shard growth or
					// shrink) rebuilds templates instead of drawing the old
					// active slice (which hides appended instances).
					ginstance->instance_count = new_instance_count;
					RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
					if (renderer != nullptr) {
						renderer->gdr_list_input_generation++;
						renderer->gdr_layout_generation++;
						renderer->gdr_render_state_generation++;
					}
				}
			}
		} break;
		default: {
			//rest of notifications of no interest
		} break;
	}
}
void RenderForwardClustered::_geometry_instance_dependency_deleted(const RID &p_dependency, DependencyTracker *p_tracker) {
	static_cast<RenderGeometryInstance *>(p_tracker->userdata)->_mark_dirty();
	static_cast<GeometryInstanceForwardClustered *>(p_tracker->userdata)->data->dirty_dependencies = true;
}

RenderGeometryInstance *RenderForwardClustered::geometry_instance_create(RID p_base) {
	RSE::InstanceType type = RSG::utilities->get_base_type(p_base);
	ERR_FAIL_COND_V(!((1 << type) & RSE::INSTANCE_GEOMETRY_MASK), nullptr);

	GeometryInstanceForwardClustered *ginstance = geometry_instance_alloc.alloc();
	ginstance->data = memnew(GeometryInstanceForwardClustered::Data);

	ginstance->data->base = p_base;
	ginstance->data->base_type = type;
	ginstance->data->dependency_tracker.userdata = ginstance;
	ginstance->data->dependency_tracker.changed_callback = _geometry_instance_dependency_changed;
	ginstance->data->dependency_tracker.deleted_callback = _geometry_instance_dependency_deleted;

	ginstance->_mark_dirty();

	return ginstance;
}

/**
 * Mirrors the base skeleton RID into a local cache field.
 *
 * Purpose: `_fill_render_list` runs for every geometry instance each frame and
 * only needs to know the skeleton RID, not the rest of `Data`. Storing it in
 * the instance avoids chasing the separately allocated Data cache line for the
 * 102K-part render-list fill.
 * Parameters: p_skeleton - renderer skeleton RID (or invalid).
 * Returns: Nothing.
 * Side effects: Updates RenderGeometryInstanceBase::data->skeleton and the
 * cached gdr_skeleton_rid mirror, and invalidates the persistent render-list
 * layout cache generation.
 * Thread safety: Main/render thread setter; caller owns instance lifetime.
 * Performance: O(1); one extra RID store and one generation bump per skeleton
 * assignment.
 * Limitations: Cache must stay in sync with all skeleton changes, which go
 * through this virtual setter.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_skeleton(RID p_skeleton) {
	RenderGeometryInstanceBase::set_skeleton(p_skeleton);
	gdr_skeleton_rid = p_skeleton;
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

/**
 * Mirrors mesh-instance validity changes into cached render-list validation.
 *
 * Purpose: A mesh-instance source makes an instance permanently dynamic; the
 * cached layout validity depends on that source being present, so any change
 * must invalidate reuse even though the base setter already marks geometry
 * dirty for descriptor rebuild.
 * Parameters: p_mesh_instance - mesh instance RID (or invalid).
 * Returns: Nothing.
 * Side effects: Calls the base setter (marks geometry dirty) and bumps
 * gdr_list_input_generation.
 * Thread safety: Main/render thread setter.
 * Performance: O(1).
 * Limitations: None.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_mesh_instance(RID p_mesh_instance) {
	RenderGeometryInstanceBase::set_mesh_instance(p_mesh_instance);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

/**
 * Registers/clears GPU-driven BoneAttachment prop source metadata.
 *
 * Purpose: Stores the static skeleton/bone/local-transform mapping used by the
 * GDR attachment pass to derive this prop's transform and bounds from the GPU
 * global-pose mirror. Called only on registration transitions or skeleton
 * world-transform refreshes, not per frame.
 * Parameters: p_skeleton - renderer skeleton RID; p_bone - bone index;
 * p_skeleton_world - skeleton node world transform; p_mesh_local - prop
 * MeshInstance3D local transform; p_enabled - enable GPU path or clear it.
 * Returns: Nothing.
 * Side effects: Updates cached fields, forces transform storage when enabled
 * and queues the instance's persistent metadata/attachment record for upload.
 * Thread safety: Render-thread only.
 * Performance: O(1); no surface rebuild or allocation.
 * Limitations: Requires a mesh instance with a valid GDR id (allocated later
 * automatically if needed) and float builds; render-list semantics are
 * otherwise unchanged.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_gdr_attachment(RID p_skeleton, int32_t p_bone, const Transform3D &p_skeleton_world, const Transform3D &p_mesh_local, bool p_enabled) {
	if (gdr_attachment_enabled == p_enabled &&
			gdr_attachment_skeleton == p_skeleton &&
			gdr_attachment_bone == p_bone &&
			gdr_attachment_skeleton_world == p_skeleton_world &&
			gdr_attachment_mesh_local == p_mesh_local) {
		return;
	}
	// A skeleton world-transform refresh (moving root / skeleton) changes only the
	// GPU-derived prop transform metadata, not render-list membership, ordering or
	// flags. Treating it as a layout input invalidated the persistent render-list
	// layout cache every frame for moving attachment-bearing instances (for
	// example the human-priest strand/ring/censer props), forcing a full CPU
	// render-list fill. Only genuine registration changes
	// (enable/skeleton/bone/mesh-local) invalidate the layout; skeleton-world
	// changes re-upload metadata only.
	const bool layout_changed = gdr_attachment_enabled != p_enabled ||
			gdr_attachment_skeleton != p_skeleton ||
			gdr_attachment_bone != p_bone ||
			gdr_attachment_mesh_local != p_mesh_local;
	gdr_attachment_skeleton = p_enabled ? p_skeleton : RID();
	gdr_attachment_bone = p_enabled ? p_bone : -1;
	gdr_attachment_skeleton_world = p_enabled ? p_skeleton_world : Transform3D();
	gdr_attachment_mesh_local = p_enabled ? p_mesh_local : Transform3D();
	gdr_attachment_enabled = p_enabled;
	if (p_enabled) {
		// The GPU-derived transform must be written even when the CPU-side
		// initial transform is identity.
		store_transform_cache = true;
	}
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		if (layout_changed) {
			renderer->gdr_list_input_generation++;
		}
		renderer->_gdr_mark_instance_dirty(this);
	}
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_aabb(const AABB &p_aabb, const AABB &p_transformed_aabb) {
	RenderGeometryInstanceBase::set_aabb(p_aabb, p_transformed_aabb);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr && gdr_instance_id != UINT32_MAX && renderer->gdr_spatial_bounds_tracking) {
		gdr_bounds_dirty = true;
		renderer->_gdr_queue_pending_bounds_event(this);
	}
}

/**
 * Updates fade range and invalidates the persistent render-list layout.
 *
 * Purpose: Fade flags/alpha can change render-list membership and flags, so
 * the cached layout must fall back to a full fill.
 * Parameters: See RenderGeometryInstance::set_fade_range().
 * Returns: Nothing.
 * Side effects: Calls the base setter and bumps gdr_list_input_generation.
 * Thread safety: Render-thread/main-thread setter.
 * Performance: O(1).
 * Limitations: None.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_fade_range(bool p_enable_near, float p_near_begin, float p_near_end, bool p_enable_far, float p_far_begin, float p_far_end) {
	RenderGeometryInstanceBase::set_fade_range(p_enable_near, p_near_begin, p_near_end, p_enable_far, p_far_begin, p_far_end);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

/**
 * Updates parent fade alpha and invalidates the persistent render-list layout.
 *
 * Purpose: Parent fade alpha participates in fade flags/alpha classification
 * and must invalidate cached layout reuse.
 * Parameters: p_alpha - parent fade alpha.
 * Returns: Nothing.
 * Side effects: Calls the base setter and bumps gdr_list_input_generation.
 * Thread safety: Render-thread/main-thread setter.
 * Performance: O(1).
 * Limitations: None.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_parent_fade_alpha(float p_alpha) {
	RenderGeometryInstanceBase::set_parent_fade_alpha(p_alpha);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

/**
 * Updates forced alpha and invalidates the persistent render-list layout.
 *
 * Purpose: Transparency changes `force_alpha`, affecting fade flags and alpha
 * list classification; cached layout reuse must be invalidated.
 * Parameters: p_transparency - transparency value.
 * Returns: Nothing.
 * Side effects: Calls the base setter and bumps gdr_list_input_generation.
 * Thread safety: Render-thread/main-thread setter.
 * Performance: O(1).
 * Limitations: None.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_transparency(float p_transparency) {
	RenderGeometryInstanceBase::set_transparency(p_transparency);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

/**
 * See render_forward_clustered.h: marks an instance dirty when its LOD bias
 * changes so the GPU LOD model scale in GdrInstanceMeta is refreshed.
 *
 * Purpose: Keeps the GPU-selected LOD consistent with mesh_surface_get_lod()
 * when gameplay changes an instance's LOD bias.
 * Parameters: p_lod_bias - new LOD bias forwarded to the base implementation.
 * Returns: Nothing.
 * Side effects: Updates lod_bias and queues the instance metadata for upload.
 * Thread safety: Render-thread/main-thread setter; dirty marking is spinlock
 * protected for parallel dirty-update workers.
 * Performance: O(1) branch plus dirty list push.
 * Limitations: No-op before the instance has a GDR id.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_lod_bias(float p_lod_bias) {
	RenderGeometryInstanceBase::set_lod_bias(p_lod_bias);
	if (gdr_instance_id != UINT32_MAX) {
		RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
		if (renderer != nullptr) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}
}

/**
 * Updates the instance transform and queues cached-layout bookkeeping.
 *
 * Purpose: Preserves previous-transform/motion-vector bookkeeping and GDR
 * metadata dirtying while recording pending rollover work on an event list and
 * invalidating the cached render-list layout only when mirror or non-uniform
 * scale changes. Ordinary per-frame transform updates that do not change
 * render-list flags no longer scan the whole cache to validate.
 * Parameters: p_transform - new local-to-world transform; p_aabb - local
 * bounds; p_transformed_aabb - world bounds.
 * Returns: Nothing.
 * Side effects: Updates prev_transform/transform_status, base instance fields,
 * queues the instance for cached rollover processing, bumps
 * gdr_list_input_generation on mirror/non-uniform-scale changes and marks GDR
 * metadata dirty when the instance has a GDR id.
 * Thread safety: Main/render thread setter; dirty marking is spinlock
 * protected for parallel workers.
 * Performance: O(1) plus one intrusive list add when not already queued.
 * Limitations: Rollover processing occurs on the next render fill whose
 * cached layout epoch includes this instance or on the exact full fill.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_transform(const Transform3D &p_transform, const AABB &p_aabb, const AABB &p_transformed_aabb) {
	uint64_t frame = RSG::rasterizer->get_frame_number();
	if (frame != prev_transform_change_frame) {
		prev_transform = transform;
		prev_transform_change_frame = frame;
		transform_status = TransformStatus::MOVED;
	} else if (unlikely(transform_status == TransformStatus::TELEPORTED)) {
		prev_transform = transform;
	}

	const bool old_mirror = mirror;
	const bool old_non_uniform_scale = non_uniform_scale;
	RenderGeometryInstanceBase::set_transform(p_transform, p_aabb, p_transformed_aabb);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->_gdr_queue_pending_transform_event(this);
		if (old_mirror != mirror || old_non_uniform_scale != non_uniform_scale) {
			renderer->gdr_list_input_generation++;
		}
		if (gdr_instance_id != UINT32_MAX) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}
}

/**
 * Updates layer masking and invalidates cached render-list layout reuse.
 *
 * Purpose: Layer changes affect CPU visibility culling and therefore which
 * instances reach the cached opaque list; bumping the input generation forces
 * the next cached fill to rebuild from the exact full fill instead of reusing
 * a stale layout.
 * Parameters: p_layer_mask - new cull layer mask.
 * Returns: Nothing.
 * Side effects: Calls the base setter, bumps gdr_list_input_generation and
 * marks GDR metadata dirty when the instance has a GDR id.
 * Thread safety: Main/render thread setter.
 * Performance: O(1).
 * Limitations: None.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::set_layer_mask(uint32_t p_layer_mask) {
	RenderGeometryInstanceBase::set_layer_mask(p_layer_mask);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
		if (gdr_instance_id != UINT32_MAX) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_instance_shader_uniforms_offset(int32_t p_offset) {
	RenderGeometryInstanceBase::set_instance_shader_uniforms_offset(p_offset);
	if (gdr_instance_id != UINT32_MAX) {
		RenderForwardClustered::get_singleton()->_gdr_mark_instance_dirty(this);
	}
}

/**
 * Resets motion-vector history for this instance.
 *
 * Purpose: Preserves the teleported transform status/motion-vector reset and
 * marks GDR metadata dirty while queuing the instance for cached-layout
 * rollover processing without scanning every cached instance each frame.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Copies transform to prev_transform, sets TELEPORTED status,
 * queues the instance on the pending-transform list and marks GDR metadata
 * dirty when the instance has a GDR id.
 * Thread safety: Render/main thread setter.
 * Performance: O(1) plus one intrusive list add when not already queued.
 * Limitations: Rollover is consumed by a later full fill or cached fill whose
 * epoch includes this instance.
 */
void RenderForwardClustered::GeometryInstanceForwardClustered::reset_motion_vectors() {
	prev_transform = transform;
	transform_status = TransformStatus::TELEPORTED;
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->_gdr_queue_pending_transform_event(this);
		if (gdr_instance_id != UINT32_MAX) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_use_lightmap(RID p_lightmap_instance, const Rect2 &p_lightmap_uv_scale, int p_lightmap_slice_index) {
	lightmap_instance = p_lightmap_instance;
	lightmap_uv_scale = p_lightmap_uv_scale;
	lightmap_slice_index = p_lightmap_slice_index;
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
		if (gdr_instance_id != UINT32_MAX) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}

	_mark_dirty();
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_ignore_all_culling(bool p_enabled) {
	RenderGeometryInstanceBase::set_ignore_all_culling(p_enabled);
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
		if (gdr_instance_id != UINT32_MAX) {
			renderer->_gdr_mark_instance_dirty(this);
		}
	}
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_lightmap_capture(const Color *p_sh9) {
	if (p_sh9) {
		if (lightmap_sh == nullptr) {
			lightmap_sh = RenderForwardClustered::get_singleton()->geometry_instance_lightmap_sh.alloc();
		}

		memcpy(lightmap_sh->sh, p_sh9, sizeof(Color) * 9);
	} else {
		if (lightmap_sh != nullptr) {
			RenderForwardClustered::get_singleton()->geometry_instance_lightmap_sh.free(lightmap_sh);
			lightmap_sh = nullptr;
		}
	}
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
	_mark_dirty();
}

/**
 * Frees one geometry instance and its owned caches.
 *
 * Purpose: Releases surface caches, GDR IDs, lightmap capture storage and heap
 * data for a geometry instance while unlinking it from cached-layout event
 * queues before memory is reused.
 * Parameters: p_geometry_instance - instance to destroy; must be a
 * GeometryInstanceForwardClustered pointer created by the renderer.
 * Returns: Nothing.
 * Side effects: Removes the instance from pending transform/bounds queues,
 * frees surface caches/lightmap SH/GDR IDs, deletes Data and returns the
 * instance memory to the pool.
 * Thread safety: Render-thread only.
 * Performance: O(surfaces) plus O(1) list removals.
 * Limitations: Caller must not use the pointer afterwards.
 */
void RenderForwardClustered::geometry_instance_free(RenderGeometryInstance *p_geometry_instance) {
	GeometryInstanceForwardClustered *ginstance = static_cast<GeometryInstanceForwardClustered *>(p_geometry_instance);
	ERR_FAIL_NULL(ginstance);
	_gdr_remove_pending_transform_event(ginstance);
	_gdr_remove_pending_bounds_event(ginstance);
	if (ginstance->lightmap_sh != nullptr) {
		geometry_instance_lightmap_sh.free(ginstance->lightmap_sh);
	}
	GeometryInstanceSurfaceDataCache *surf = ginstance->surface_caches;
	while (surf) {
		GeometryInstanceSurfaceDataCache *next = surf->next;
		_gdr_free_surface_id(surf->gdr_surface_id);
		geometry_instance_surface_alloc.free(surf);
		surf = next;
	}
	_gdr_free_instance_id(ginstance->gdr_instance_id);
	ginstance->gdr_instance_id = UINT32_MAX;
	memdelete(ginstance->data);
	geometry_instance_alloc.free(ginstance);
}

uint32_t RenderForwardClustered::geometry_instance_get_pair_mask() {
	return (1 << RSE::INSTANCE_VOXEL_GI);
}

void RenderForwardClustered::mesh_generate_pipelines(RID p_mesh, bool p_background_compilation) {
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	RendererRD::MeshStorage *mesh_storage = RendererRD::MeshStorage::get_singleton();
	RID shadow_mesh = mesh_storage->mesh_get_shadow_mesh(p_mesh);
	uint32_t surface_count = 0;
	const RID *materials = mesh_storage->mesh_get_surface_count_and_materials(p_mesh, surface_count);
	Vector<ShaderPipelinePair> pipeline_pairs;
	for (uint32_t i = 0; i < surface_count; i++) {
		if (materials[i].is_null()) {
			continue;
		}

		void *mesh_surface = mesh_storage->mesh_get_surface(p_mesh, i);
		void *mesh_surface_shadow = mesh_surface;
		SceneShaderForwardClustered::MaterialData *material = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(materials[i], RendererRD::MaterialStorage::SHADER_TYPE_3D));
		if (material == nullptr || !material->shader_data->is_valid()) {
			continue;
		}

		SceneShaderForwardClustered::ShaderData *shader = material->shader_data;
		SceneShaderForwardClustered::ShaderData *shader_shadow = shader;
		if (material->shader_data->uses_shared_shadow_material()) {
			SceneShaderForwardClustered::MaterialData *material_shadow = static_cast<SceneShaderForwardClustered::MaterialData *>(material_storage->material_get_data(scene_shader.default_material, RendererRD::MaterialStorage::SHADER_TYPE_3D));
			if (material_shadow != nullptr) {
				shader_shadow = material_shadow->shader_data;
				if (shadow_mesh.is_valid()) {
					mesh_surface_shadow = mesh_storage->mesh_get_surface(shadow_mesh, i);
				}
			}
		}

		if (!shader->is_valid()) {
			continue;
		}

		SurfacePipelineData surface;
		surface.mesh_surface = mesh_surface;
		surface.mesh_surface_shadow = mesh_surface_shadow;
		surface.shader = shader;
		surface.shader_shadow = shader_shadow;
		surface.instanced = mesh_storage->mesh_needs_instance(p_mesh, true);
		surface.uses_opaque = !material->shader_data->uses_alpha_pass();
		surface.uses_transparent = material->shader_data->uses_alpha_pass();
		surface.uses_depth = surface.uses_opaque || (surface.uses_transparent && material->shader_data->uses_depth_in_alpha_pass());
		surface.can_use_lightmap = mesh_storage->mesh_surface_get_format(mesh_surface) & RSE::ARRAY_FORMAT_TEX_UV2;
		_mesh_compile_pipelines_for_surface(surface, global_pipeline_data_required, RSE::PIPELINE_SOURCE_MESH, &pipeline_pairs);
	}

	// Wait for all the pipelines that were compiled. This will force the loader to wait on all ubershader pipelines to be ready.
	if (!p_background_compilation && !pipeline_pairs.is_empty()) {
		for (ShaderPipelinePair pair : pipeline_pairs) {
			pair.first->pipeline_hash_map.wait_for_pipeline(pair.second.hash());
		}
	}
}

uint32_t RenderForwardClustered::get_pipeline_compilations(RSE::PipelineSource p_source) {
	return scene_shader.get_pipeline_compilations(p_source);
}

void RenderForwardClustered::enable_features(BitField<FeatureBits> p_feature_bits) {
	if (p_feature_bits.has_flag(FEATURE_MULTIVIEW_BIT)) {
		scene_shader.enable_multiview_shader_group();
	}

	if (p_feature_bits.has_flag(FEATURE_ADVANCED_BIT)) {
		scene_shader.enable_advanced_shader_group(p_feature_bits.has_flag(FEATURE_MULTIVIEW_BIT));
	}

	if (p_feature_bits.has_flag(FEATURE_VRS_BIT)) {
		gi.enable_vrs_shader_group();
	}
}

String RenderForwardClustered::get_name() const {
	return "forward_clustered";
}

void RenderForwardClustered::GeometryInstanceForwardClustered::pair_voxel_gi_instances(const RID *p_voxel_gi_instances, uint32_t p_voxel_gi_instance_count) {
	if (p_voxel_gi_instance_count > 0) {
		voxel_gi_instances[0] = p_voxel_gi_instances[0];
	} else {
		voxel_gi_instances[0] = RID();
	}

	if (p_voxel_gi_instance_count > 1) {
		voxel_gi_instances[1] = p_voxel_gi_instances[1];
	} else {
		voxel_gi_instances[1] = RID();
	}
	RenderForwardClustered *renderer = RenderForwardClustered::get_singleton();
	if (renderer != nullptr) {
		renderer->gdr_list_input_generation++;
	}
}

void RenderForwardClustered::GeometryInstanceForwardClustered::set_softshadow_projector_pairing(bool p_softshadow, bool p_projector) {
	using_projectors = p_projector;
	using_softshadows = p_softshadow;
	_mark_dirty();
}

void RenderForwardClustered::_update_shader_quality_settings() {
	SceneShaderForwardClustered::ShaderSpecialization specialization = {};
	specialization.decal_use_mipmaps = decals_get_filter() == RSE::DECAL_FILTER_NEAREST_MIPMAPS ||
			decals_get_filter() == RSE::DECAL_FILTER_LINEAR_MIPMAPS ||
			decals_get_filter() == RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC ||
			decals_get_filter() == RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC;
	;
	specialization.projector_use_mipmaps = light_projectors_get_filter() == RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS ||
			light_projectors_get_filter() == RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS ||
			light_projectors_get_filter() == RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC ||
			light_projectors_get_filter() == RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC;

	specialization.soft_shadow_samples = soft_shadow_samples_get();
	specialization.penumbra_shadow_samples = penumbra_shadow_samples_get();
	specialization.directional_soft_shadow_samples = directional_soft_shadow_samples_get();
	specialization.directional_penumbra_shadow_samples = directional_penumbra_shadow_samples_get();
	specialization.use_lightmap_bicubic_filter = lightmap_filter_bicubic_get();
	specialization.fog_use_legacy_blending = fog_use_legacy_blending_get();
	scene_shader.set_default_specialization(specialization);

	base_uniforms_changed(); //also need this
}

RenderForwardClustered::RenderForwardClustered() {
	singleton = this;

	gdr_shadow_bounds_readback = memnew(GdrShadowBoundsReadback);
	gdr_shadow_bounds_readback->set_owner(this);

	/* SCENE SHADER */

	{
		String defines;
		defines += "\n#define MAX_ROUGHNESS_LOD " + itos(get_roughness_layers() - 1) + ".0\n";
		if (is_using_radiance_octmap_array()) {
			defines += "\n#define USE_RADIANCE_OCTMAP_ARRAY \n";
		}
		defines += "\n#define SDFGI_OCT_SIZE " + itos(gi.sdfgi_get_lightprobe_octahedron_size()) + "\n";
		defines += "\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS " + itos(MAX_DIRECTIONAL_LIGHTS) + "\n";

		bool force_vertex_shading = GLOBAL_GET("rendering/shading/overrides/force_vertex_shading");
		if (force_vertex_shading) {
			defines += "\n#define USE_VERTEX_LIGHTING\n";
		}

		bool multi_bounce_occlusion = GLOBAL_GET("rendering/lights_and_shadows/multi_bounce_occlusion/enabled");
		if (multi_bounce_occlusion) {
			defines += "\n#define MULTI_BOUNCE_OCCLUSION_ENABLED\n";
		}

		bool specular_occlusion = GLOBAL_GET("rendering/reflections/specular_occlusion/enabled");
		if (!specular_occlusion) {
			defines += "\n#define SPECULAR_OCCLUSION_DISABLED\n";
		}

#ifdef MODULE_TEXTURE_STREAMING_ENABLED
		bool texture_streaming = GLOBAL_GET("rendering/textures/streaming/enabled");
		if (texture_streaming) {
			defines += "\n#define TEXTURE_STREAMING\n";

			bool prepass_enabled = GLOBAL_GET("rendering/driver/depth_prepass/enable");
			if (prepass_enabled) {
				defines += "\n#define TEXTURE_STREAMING_DEPTH_PREPASS\n";
			}
		}
#endif

		{
			//lightmaps
			scene_state.max_lightmaps = MAX_LIGHTMAPS;
			defines += "\n#define MAX_LIGHTMAP_TEXTURES " + itos(scene_state.max_lightmaps) + "\n";
			defines += "\n#define MAX_LIGHTMAPS " + itos(scene_state.max_lightmaps) + "\n";

			scene_state.lightmap_buffer = RD::get_singleton()->storage_buffer_create(sizeof(LightmapData) * scene_state.max_lightmaps);
		}
		{
			//captures
			scene_state.max_lightmap_captures = 2048;
			scene_state.lightmap_captures = memnew_arr(LightmapCaptureData, scene_state.max_lightmap_captures);
			scene_state.lightmap_capture_buffer = RD::get_singleton()->storage_buffer_create(sizeof(LightmapCaptureData) * scene_state.max_lightmap_captures);
		}
		{
			defines += "\n#define MATERIAL_UNIFORM_SET " + itos(MATERIAL_UNIFORM_SET) + "\n";
		}
#ifdef REAL_T_IS_DOUBLE
		{
			defines += "\n#define USE_DOUBLE_PRECISION \n";
		}
#endif

		scene_shader.init(defines);
	}

	/* shadow sampler */
	{
		RD::SamplerState sampler;
		sampler.mag_filter = RD::SAMPLER_FILTER_NEAREST;
		sampler.min_filter = RD::SAMPLER_FILTER_NEAREST;
		sampler.enable_compare = true;
		sampler.compare_op = RD::COMPARE_OP_GREATER;
		shadow_sampler = RD::get_singleton()->sampler_create(sampler);
	}

	/* GDR GPU culling compute shader */
	{
		Vector<String> modes;
		modes.push_back("\n");
		gdr_cull_shader.initialize(modes, "", Vector<RD::PipelineImmutableSampler>(), Vector<uint64_t>());
		gdr_cull_shader_version = gdr_cull_shader.version_create();
		gdr_cull_pipeline = RD::get_singleton()->compute_pipeline_create(gdr_cull_shader.version_get_shader(gdr_cull_shader_version, 0));
	}

	/* GDR instance preparation compute shader */
	{
		Vector<String> modes;
		modes.push_back("\n");
		Vector<uint64_t> dynamic_buffers;
		dynamic_buffers.push_back(ShaderRD::DynamicBuffer::encode(0, 3));
		gdr_prep_shader.initialize(modes, "", Vector<RD::PipelineImmutableSampler>(), dynamic_buffers);
		gdr_prep_shader_version = gdr_prep_shader.version_create();
		gdr_prep_pipeline = RD::get_singleton()->compute_pipeline_create(gdr_prep_shader.version_get_shader(gdr_prep_shader_version, 0));
	}

	/* GDR GPU animation AABB compute shader */
	{
		Vector<String> modes;
		modes.push_back("\n");
		gdr_anim_aabb_shader.initialize(modes, "", Vector<RD::PipelineImmutableSampler>(), Vector<uint64_t>());
		gdr_anim_aabb_shader_version = gdr_anim_aabb_shader.version_create();
		gdr_anim_aabb_pipeline = RD::get_singleton()->compute_pipeline_create(gdr_anim_aabb_shader.version_get_shader(gdr_anim_aabb_shader_version, 0));
	}

	{
		Vector<String> modes;
		modes.push_back("\n");
		best_fit_normal.shader.initialize(modes);
		best_fit_normal.shader_version = best_fit_normal.shader.version_create();
		best_fit_normal.pipeline = RD::get_singleton()->compute_pipeline_create(best_fit_normal.shader.version_get_shader(best_fit_normal.shader_version, 0));

		RD::TextureFormat tformat;
		tformat.format = RD::DATA_FORMAT_R8_UNORM;
		tformat.width = 1024;
		tformat.height = 1024;
		tformat.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
		tformat.texture_type = RD::TEXTURE_TYPE_2D;
		best_fit_normal.texture = RD::get_singleton()->texture_create(tformat, RD::TextureView());

		RID shader = best_fit_normal.shader.version_get_shader(best_fit_normal.shader_version, 0);
		ERR_FAIL_COND(shader.is_null());

		Vector<RD::Uniform> uniforms;

		{
			RD::Uniform u;
			u.binding = 0;
			u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
			u.append_id(best_fit_normal.texture);
			uniforms.push_back(u);
		}
		RID uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);

		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, best_fit_normal.pipeline);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
		RD::get_singleton()->compute_list_dispatch_threads(compute_list, tformat.width, tformat.height, 1);
		RD::get_singleton()->compute_list_end();
	}

	/* DFG LUT */
	{
		Vector<String> modes;
		modes.push_back("\n");
		dfg_lut.shader.initialize(modes);
		dfg_lut.shader_version = dfg_lut.shader.version_create();
		dfg_lut.pipeline = RD::get_singleton()->compute_pipeline_create(dfg_lut.shader.version_get_shader(dfg_lut.shader_version, 0));

		RD::TextureFormat tformat;
		tformat.format = RD::DATA_FORMAT_R16G16_SFLOAT;
		tformat.width = 128;
		tformat.height = 128;
		tformat.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
		tformat.texture_type = RD::TEXTURE_TYPE_2D;
		dfg_lut.texture = RD::get_singleton()->texture_create(tformat, RD::TextureView());

		RID shader = dfg_lut.shader.version_get_shader(dfg_lut.shader_version, 0);
		ERR_FAIL_COND(shader.is_null());

		Vector<RD::Uniform> uniforms;

		{
			RD::Uniform u;
			u.binding = 0;
			u.uniform_type = RD::UNIFORM_TYPE_IMAGE;
			u.append_id(dfg_lut.texture);
			uniforms.push_back(u);
		}
		RID uniform_set = RD::get_singleton()->uniform_set_create(uniforms, shader, 0);

		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
		RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, dfg_lut.pipeline);
		RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set, 0);
		RD::get_singleton()->compute_list_dispatch_threads(compute_list, tformat.width, tformat.height, 1);
		RD::get_singleton()->compute_list_end();
	}

	_update_shader_quality_settings();
	_update_global_pipeline_data_requirements_from_project();

	taa = memnew(RendererRD::TAA);
	fsr2_effect = memnew(RendererRD::FSR2Effect);
	ss_effects = memnew(RendererRD::SSEffects);
#ifdef METAL_MFXTEMPORAL_ENABLED
	motion_vectors_store = memnew(RendererRD::MotionVectorsStore);
	mfx_temporal_effect = memnew(RendererRD::MFXTemporalEffect);
#endif
}

RenderForwardClustered::~RenderForwardClustered() {
	if (gdr_shadow_bounds_readback != nullptr) {
		// Any in-flight async read-back Callable targets this object; deleting it
		// makes the deferred callback a safe no-op (ObjectDB lookup fails).
		memdelete(gdr_shadow_bounds_readback);
		gdr_shadow_bounds_readback = nullptr;
	}

	if (ss_effects != nullptr) {
		memdelete(ss_effects);
		ss_effects = nullptr;
	}

	if (taa != nullptr) {
		memdelete(taa);
		taa = nullptr;
	}

	if (fsr2_effect) {
		memdelete(fsr2_effect);
		fsr2_effect = nullptr;
	}

#ifdef METAL_MFXTEMPORAL_ENABLED
	if (mfx_temporal_effect) {
		memdelete(mfx_temporal_effect);
		mfx_temporal_effect = nullptr;
	}

	if (motion_vectors_store) {
		memdelete(motion_vectors_store);
		motion_vectors_store = nullptr;
	}
#endif

	RD::get_singleton()->free_rid(shadow_sampler);
	RSG::light_storage->directional_shadow_atlas_set_size(0);

	RD::get_singleton()->free_rid(best_fit_normal.pipeline);
	RD::get_singleton()->free_rid(best_fit_normal.texture);
	best_fit_normal.shader.version_free(best_fit_normal.shader_version);

	RD::get_singleton()->free_rid(dfg_lut.pipeline);
	RD::get_singleton()->free_rid(dfg_lut.texture);
	dfg_lut.shader.version_free(dfg_lut.shader_version);

	if (ltc.lut1_texture.is_valid()) {
		RS::get_singleton()->free_rid(ltc.lut1_texture);
	}
	if (ltc.lut2_texture.is_valid()) {
		RS::get_singleton()->free_rid(ltc.lut2_texture);
	}

	{
		for (const RID &rid : scene_state.uniform_buffers) {
			RD::get_singleton()->free_rid(rid);
		}
		for (const RID &rid : scene_state.implementation_uniform_buffers) {
			RD::get_singleton()->free_rid(rid);
		}
		RD::get_singleton()->free_rid(scene_state.lightmap_buffer);
		RD::get_singleton()->free_rid(scene_state.lightmap_capture_buffer);
		for (uint32_t i = 0; i < RENDER_LIST_MAX; i++) {
			scene_state.instance_buffer[i].uninit();
		}
		memdelete_arr(scene_state.lightmap_captures);
	}

	for (const RID &rid : gdr_indirect_buffers) {
		if (rid.is_valid()) {
			RD::get_singleton()->free_rid(rid);
		}
	}
	gdr_indirect_buffers.clear();
	gdr_indirect_buffer_capacities.clear();

	for (GdrCullUniformEntry &entry : gdr_cull_uniform_sets) {
		_gdr_free_cull_uniform_set(entry.uniform_set);
	}
	gdr_cull_uniform_sets.clear();
	for (int i = 0; i < RENDER_LIST_MAX; i++) {
		for (GdrRenderListCacheEntry &entry : gdr_render_list_cache[i]) {
			if (entry.template_buffer.is_valid()) {
				RD::get_singleton()->free_rid(entry.template_buffer);
			}
		}
		gdr_render_list_cache[i].clear();
	}
	if (gdr_cull_pipeline.is_valid()) {
		RD::get_singleton()->free_rid(gdr_cull_pipeline);
	}
	if (gdr_cull_shader_version.is_valid()) {
		gdr_cull_shader.version_free(gdr_cull_shader_version);
	}

	for (int i = 0; i < RENDER_LIST_MAX; i++) {
		_gdr_free_prep_uniform_set(gdr_prep_uniform_sets[i]);
	}
	if (gdr_instance_meta_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_instance_meta_buffer);
	}
	if (gdr_surface_meta_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_surface_meta_buffer);
	}
	if (gdr_lod_profile_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_lod_profile_buffer);
	}
	if (gdr_anim_aabb_uniform_set.is_valid() && RD::get_singleton()->uniform_set_is_valid(gdr_anim_aabb_uniform_set)) {
		RD::get_singleton()->free_rid(gdr_anim_aabb_uniform_set);
	}
	if (gdr_instance_aabb_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_instance_aabb_buffer);
	}
	if (gdr_instance_attachment_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_instance_attachment_buffer);
	}
	if (gdr_anim_aabb_shadow_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_anim_aabb_shadow_buffer);
	}
	if (gdr_aabb_surface_profile_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_aabb_surface_profile_buffer);
	}
	if (gdr_aabb_bone_entry_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_aabb_bone_entry_buffer);
	}
	if (gdr_anim_aabb_pipeline.is_valid()) {
		RD::get_singleton()->free_rid(gdr_anim_aabb_pipeline);
	}
	if (gdr_anim_aabb_shader_version.is_valid()) {
		gdr_anim_aabb_shader.version_free(gdr_anim_aabb_shader_version);
	}
	for (int i = 0; i < RENDER_LIST_MAX; i++) {
		if (gdr_element_desc_buffers[i].is_valid()) {
			RD::get_singleton()->free_rid(gdr_element_desc_buffers[i]);
		}
	}
	if (gdr_dirty_instance_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_dirty_instance_buffer);
	}
	if (gdr_dirty_surface_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_dirty_surface_buffer);
	}
	if (gdr_dirty_bounds_buffer.is_valid()) {
		RD::get_singleton()->free_rid(gdr_dirty_bounds_buffer);
	}
	if (gdr_prep_pipeline.is_valid()) {
		RD::get_singleton()->free_rid(gdr_prep_pipeline);
	}
	if (gdr_prep_shader_version.is_valid()) {
		gdr_prep_shader.version_free(gdr_prep_shader_version);
	}

	while (sdfgi_framebuffer_size_cache.begin()) {
		RD::get_singleton()->free_rid(sdfgi_framebuffer_size_cache.begin()->value);
		sdfgi_framebuffer_size_cache.remove(sdfgi_framebuffer_size_cache.begin());
	}
}
