/**************************************************************************/
/*  render_forward_clustered.h                                            */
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
#include "core/os/spin_lock.h"
#include "core/templates/paged_allocator.h"
#include "servers/rendering/multi_uma_buffer.h"
#include "servers/rendering/renderer_rd/cluster_builder_rd.h"
#include "servers/rendering/renderer_rd/effects/fsr2.h"
#include "servers/rendering/renderer_rd/effects/motion_vectors_store.h"
#include "servers/rendering/renderer_rd/effects/ss_effects.h"
#include "servers/rendering/renderer_rd/effects/taa.h"
#include "servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.h"
#include "servers/rendering/renderer_rd/renderer_scene_render_rd.h"
#include "servers/rendering/renderer_rd/shaders/forward_clustered/best_fit_normal.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/forward_clustered/cull.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/forward_clustered/instance_prep.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/gdr_anim_aabb.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/forward_clustered/integrate_dfg.glsl.gen.h"

#ifdef METAL_ENABLED
#include "servers/rendering/renderer_rd/effects/metal_fx.h"
#endif

#define RB_SCOPE_FORWARD_CLUSTERED SNAME("forward_clustered")

#define RB_TEX_SPECULAR SNAME("specular")
#define RB_TEX_SPECULAR_MSAA SNAME("specular_msaa")
#define RB_TEX_NORMAL_ROUGHNESS SNAME("normal_roughness")
#define RB_TEX_NORMAL_ROUGHNESS_MSAA SNAME("normal_roughness_msaa")
#define RB_TEX_VOXEL_GI SNAME("voxel_gi")
#define RB_TEX_VOXEL_GI_MSAA SNAME("voxel_gi_msaa")

namespace RendererSceneRenderImplementation {

class RenderForwardClustered : public RendererSceneRenderRD {
	friend SceneShaderForwardClustered;

	enum {
		SCENE_UNIFORM_SET = 0,
		RENDER_PASS_UNIFORM_SET = 1,
		TRANSFORMS_UNIFORM_SET = 2,
		MATERIAL_UNIFORM_SET = 3,
	};

	enum {
		SDFGI_MAX_CASCADES = 8,
		MAX_VOXEL_GI_INSTANCESS = 8,
		MAX_LIGHTMAPS = 8,
		MAX_VOXEL_GI_INSTANCESS_PER_INSTANCE = 2,
		INSTANCE_DATA_BUFFER_MIN_SIZE = 4096
	};

	enum RenderListType {
		RENDER_LIST_OPAQUE, //used for opaque objects
		RENDER_LIST_MOTION, //used for opaque objects with motion
		RENDER_LIST_ALPHA, //used for transparent objects
		RENDER_LIST_SECONDARY, //used for shadows and other objects
		RENDER_LIST_MAX
	};

	/* Scene Shader */

	SceneShaderForwardClustered scene_shader;

public:
	/* Framebuffer */

	class RenderBufferDataForwardClustered : public RenderBufferCustomDataRD {
		GDCLASS(RenderBufferDataForwardClustered, RenderBufferCustomDataRD)

	private:
		RenderSceneBuffersRD *render_buffers = nullptr;
		RendererRD::FSR2Context *fsr2_context = nullptr;
#ifdef METAL_MFXTEMPORAL_ENABLED
		RendererRD::MFXTemporalContext *mfx_temporal_context = nullptr;
#endif

	public:
		ClusterBuilderRD *cluster_builder = nullptr;

		struct SSEffectsData {
			Projection ssil_last_frame_projections[RendererSceneRender::MAX_RENDER_VIEWS];
			Transform3D ssil_last_frame_transform;

			Projection ssr_last_frame_projections[RendererSceneRender::MAX_RENDER_VIEWS];
			Transform3D ssr_last_frame_transform;

			RendererRD::SSEffects::SSILRenderBuffers ssil;
			RendererRD::SSEffects::SSAORenderBuffers ssao;
			RendererRD::SSEffects::SSRRenderBuffers ssr;
			RendererRD::SSEffects::SSCSRenderBuffers sscs;
		} ss_effects_data;

		enum DepthFrameBufferType {
			DEPTH_FB,
			DEPTH_FB_ROUGHNESS,
			DEPTH_FB_ROUGHNESS_VOXELGI
		};

		RID render_sdfgi_uniform_set;

		void ensure_specular();
		bool has_specular() const { return render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR); }
		RID get_specular() const { return render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR); }
		RID get_specular(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR, p_layer, 0); }
		RID get_specular_msaa(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_SPECULAR_MSAA, p_layer, 0); }

		void ensure_normal_roughness_texture();
		bool has_normal_roughness() const { return render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS); }
		RID get_normal_roughness() const { return render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS); }
		RID get_normal_roughness(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS, p_layer, 0); }
		RID get_normal_roughness_msaa() const { return render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS_MSAA); }
		RID get_normal_roughness_msaa(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_NORMAL_ROUGHNESS_MSAA, p_layer, 0); }

		void ensure_voxelgi();
		bool has_voxelgi() const { return render_buffers->has_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI); }
		RID get_voxelgi() const { return render_buffers->get_texture(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI); }
		RID get_voxelgi(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI, p_layer, 0); }
		RID get_voxelgi_msaa(uint32_t p_layer) { return render_buffers->get_texture_slice(RB_SCOPE_FORWARD_CLUSTERED, RB_TEX_VOXEL_GI_MSAA, p_layer, 0); }

		void ensure_fsr2(RendererRD::FSR2Effect *p_effect);
		RendererRD::FSR2Context *get_fsr2_context() const { return fsr2_context; }

#ifdef METAL_MFXTEMPORAL_ENABLED
		bool ensure_mfx_temporal(RendererRD::MFXTemporalEffect *p_effect);
		RendererRD::MFXTemporalContext *get_mfx_temporal_context() const { return mfx_temporal_context; }
#endif

		RID get_color_only_fb();
		RID get_color_pass_fb(uint32_t p_color_pass_flags);
		RID get_depth_fb(DepthFrameBufferType p_type = DEPTH_FB);
		RID get_specular_only_fb();
		RID get_velocity_only_fb();

		virtual void configure(RenderSceneBuffersRD *p_render_buffers) override;
		virtual void free_data() override;

		static RD::DataFormat get_specular_format();
		static uint32_t get_specular_usage_bits(bool p_resolve, bool p_msaa, bool p_storage);
		static RD::DataFormat get_normal_roughness_format();
		static uint32_t get_normal_roughness_usage_bits(bool p_resolve, bool p_msaa, bool p_storage);
		static RD::DataFormat get_voxelgi_format();
		static uint32_t get_voxelgi_usage_bits(bool p_resolve, bool p_msaa, bool p_storage);
	};

private:
	virtual void setup_render_buffer_data(Ref<RenderSceneBuffersRD> p_render_buffers) override;

	RID render_base_uniform_set;

	uint64_t lightmap_texture_array_version = 0xFFFFFFFF;

	void _update_render_base_uniform_set();
	RID _setup_sdfgi_render_pass_uniform_set(RID p_albedo_texture, RID p_emission_texture, RID p_emission_aniso_texture, RID p_geom_facing_texture, const RendererRD::MaterialStorage::Samplers &p_samplers, uint32_t p_uniform_buffer_index);
	RID _setup_render_pass_uniform_set(RenderListType p_render_list, const RenderDataRD *p_render_data, bool p_is_multiview, RID p_radiance_texture, const RendererRD::MaterialStorage::Samplers &p_samplers, uint32_t p_uniform_buffer_index, bool p_use_directional_shadow_atlas = false);

	struct BestFitNormal {
		BestFitNormalShaderRD shader;
		RID shader_version;
		RID pipeline;
		RID texture;
	} best_fit_normal;

	struct IntegrateDFG {
		IntegrateDfgShaderRD shader;
		RID shader_version;
		RID pipeline;
		RID texture;
	} dfg_lut;

	struct LTC {
		RID lut1_texture;
		RID lut2_texture;
	} ltc;

	enum PassMode {
		PASS_MODE_COLOR,
		PASS_MODE_SHADOW,
		PASS_MODE_SHADOW_DP,
		PASS_MODE_DEPTH,
		PASS_MODE_DEPTH_NORMAL_ROUGHNESS,
		PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI,
		PASS_MODE_DEPTH_MATERIAL,
		PASS_MODE_SDF,
		PASS_MODE_MAX
	};

	enum ColorPassFlags {
		COLOR_PASS_FLAG_TRANSPARENT = 1 << 0,
		COLOR_PASS_FLAG_SEPARATE_SPECULAR = 1 << 1,
		COLOR_PASS_FLAG_MULTIVIEW = 1 << 2,
		COLOR_PASS_FLAG_MOTION_VECTORS = 1 << 3,
	};

	struct GeometryInstanceSurfaceDataCache;
	struct RenderElementInfo;

	struct RenderListParameters {
		GeometryInstanceSurfaceDataCache **elements = nullptr;
		RenderElementInfo *element_info = nullptr;
		int element_count = 0;
		bool reverse_cull = false;
		PassMode pass_mode = PASS_MODE_COLOR;
		uint32_t color_pass_flags = 0;
		bool no_gi = false;
		uint32_t view_count = 1;
		RID render_pass_uniform_set;
		bool force_wireframe = false;
		Vector2 uv_offset;
		float lod_distance_multiplier = 0.0;
		float screen_mesh_lod_threshold = 0.0;
		RD::FramebufferFormatID framebuffer_format = 0;
		uint32_t element_offset = 0;
		bool use_directional_soft_shadow = false;
		SceneShaderForwardClustered::ShaderSpecialization base_specialization = {};
		bool use_material_feedback = false;
		// GDR GPU culling: six camera frustum planes (normal.xyz, d) for the
		// main view. Shadow/secondary passes leave this invalid and use the
		// exact CPU-culled path.
		float gdr_frustum_planes[24] = {};
		bool gdr_frustum_valid = false;
		// GPU LOD: main camera origin matching _fill_render_list's LOD distance.
		Vector3 gdr_lod_camera_pos;

		RenderListParameters(GeometryInstanceSurfaceDataCache **p_elements, RenderElementInfo *p_element_info, int p_element_count, bool p_reverse_cull, PassMode p_pass_mode, uint32_t p_color_pass_flags, bool p_no_gi, bool p_use_directional_soft_shadows, RID p_render_pass_uniform_set, bool p_force_wireframe = false, const Vector2 &p_uv_offset = Vector2(), float p_lod_distance_multiplier = 0.0, float p_screen_mesh_lod_threshold = 0.0, uint32_t p_view_count = 1, uint32_t p_element_offset = 0, SceneShaderForwardClustered::ShaderSpecialization p_base_specialization = {}, bool p_use_material_feedback = false) {
			elements = p_elements;
			element_info = p_element_info;
			element_count = p_element_count;
			reverse_cull = p_reverse_cull;
			pass_mode = p_pass_mode;
			color_pass_flags = p_color_pass_flags;
			no_gi = p_no_gi;
			view_count = p_view_count;
			render_pass_uniform_set = p_render_pass_uniform_set;
			force_wireframe = p_force_wireframe;
			uv_offset = p_uv_offset;
			lod_distance_multiplier = p_lod_distance_multiplier;
			screen_mesh_lod_threshold = p_screen_mesh_lod_threshold;
			element_offset = p_element_offset;
			use_directional_soft_shadow = p_use_directional_soft_shadows;
			base_specialization = p_base_specialization;
			use_material_feedback = p_use_material_feedback;
		}
	};

	struct LightmapData {
		float normal_xform_and_specular_intensity[12];
		float texture_size[2];
		float exposure_normalization;
		uint32_t flags;
	};

	struct LightmapCaptureData {
		float sh[9 * 4];
	};

	// When changing any of these enums, remember to change the corresponding enums in the shader files as well.
	enum {
		INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT = 1 << 2,
		INSTANCE_DATA_FLAGS_DYNAMIC = 1 << 3,
		INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE = 1 << 4,
		INSTANCE_DATA_FLAG_USE_GI_BUFFERS = 1 << 5,
		INSTANCE_DATA_FLAG_USE_SDFGI = 1 << 6,
		INSTANCE_DATA_FLAG_USE_LIGHTMAP_CAPTURE = 1 << 7,
		INSTANCE_DATA_FLAG_USE_LIGHTMAP = 1 << 8,
		INSTANCE_DATA_FLAG_USE_SH_LIGHTMAP = 1 << 9,
		INSTANCE_DATA_FLAG_USE_VOXEL_GI = 1 << 10,
		INSTANCE_DATA_FLAG_PARTICLES = 1 << 11,
		INSTANCE_DATA_FLAG_MULTIMESH = 1 << 12,
		INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D = 1 << 13,
		INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR = 1 << 14,
		INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA = 1 << 15,
		INSTANCE_DATA_FLAGS_PARTICLE_TRAIL_SHIFT = 16,
		INSTANCE_DATA_FLAGS_PARTICLE_TRAIL_MASK = 0xFF,
		INSTANCE_DATA_FLAGS_FADE_SHIFT = 24,
		INSTANCE_DATA_FLAGS_FADE_MASK = 0xFFUL << INSTANCE_DATA_FLAGS_FADE_SHIFT
	};

	// When changing any of these enums, remember to change the corresponding enums in the shader files as well.
	enum {
		SCREEN_SPACE_EFFECTS_FLAGS_USE_SSAO = (1 << 0),
		SCREEN_SPACE_EFFECTS_FLAGS_USE_SSIL = (1 << 1),
		SCREEN_SPACE_EFFECTS_FLAGS_USE_SSR = (1 << 2),
		SCREEN_SPACE_EFFECTS_FLAGS_RESOLVE_SSR = (1 << 3),
		SCREEN_SPACE_EFFECTS_FLAGS_USE_SSCS = (1 << 4),
	};

	struct SceneState {
		// This struct is loaded into Set 1 - Binding 1, populated at start of rendering a frame, must match with shader code
		struct UBO {
			uint32_t cluster_shift;
			uint32_t cluster_width;
			uint32_t cluster_type_size;
			uint32_t max_cluster_element_count_div_32;

			uint32_t ss_effects_flags;
			float ssao_light_affect;
			float ssao_ao_affect;
			uint32_t pad1;

			float sdf_to_bounds[16];

			int32_t sdf_offset[3];
			uint32_t pad2;

			int32_t sdf_size[3];
			uint32_t gi_upscale_for_msaa;

			uint32_t volumetric_fog_enabled;
			float volumetric_fog_inv_length;
			float volumetric_fog_detail_spread;
			uint32_t volumetric_fog_pad;
		};

		struct PushConstantUbershader {
			SceneShaderForwardClustered::ShaderSpecialization specialization;
			SceneShaderForwardClustered::UbershaderConstants constants;
		};

		struct PushConstant {
			uint32_t base_index; //
			uint32_t uv_offset; //packed
			uint32_t multimesh_motion_vectors_current_offset;
			uint32_t multimesh_motion_vectors_previous_offset;
			PushConstantUbershader ubershader;
		};

		struct InstanceData {
			float transform[12];
			float compressed_aabb_position[4];
			float compressed_aabb_size[3];
			uint32_t material_feedback_index;
			float uv_scale[4];
			uint32_t flags;
			uint32_t instance_uniforms_ofs; //base offset in global buffer for instance variables
			uint32_t gi_offset; //GI information when using lightmapping (VCT or lightmap index)
			uint32_t layer_mask;
			float prev_transform[12];
			float lightmap_uv_scale[4];
#ifdef REAL_T_IS_DOUBLE
			float model_precision[4];
			float prev_model_precision[4];
#endif

			// These setters allow us to copy the data over with operation when using floats.
			inline void set_lightmap_uv_scale(const Rect2 &p_rect) {
#ifdef REAL_T_IS_DOUBLE
				lightmap_uv_scale[0] = p_rect.position.x;
				lightmap_uv_scale[1] = p_rect.position.y;
				lightmap_uv_scale[2] = p_rect.size.x;
				lightmap_uv_scale[3] = p_rect.size.y;
#else
				Rect2 *rect = reinterpret_cast<Rect2 *>(lightmap_uv_scale);
				*rect = p_rect;
#endif
			}

			inline void set_compressed_aabb(const AABB &p_aabb) {
#ifdef REAL_T_IS_DOUBLE
				compressed_aabb_position[0] = p_aabb.position.x;
				compressed_aabb_position[1] = p_aabb.position.y;
				compressed_aabb_position[2] = p_aabb.position.z;

				compressed_aabb_size[0] = p_aabb.size.x;
				compressed_aabb_size[1] = p_aabb.size.y;
				compressed_aabb_size[2] = p_aabb.size.z;
#else
				Vector3 *compressed_aabb_position_vec3 = reinterpret_cast<Vector3 *>(compressed_aabb_position);
				Vector3 *compressed_aabb_size_vec3 = reinterpret_cast<Vector3 *>(compressed_aabb_size);
				*compressed_aabb_position_vec3 = p_aabb.position;
				*compressed_aabb_size_vec3 = p_aabb.size;
#endif
			}

			inline void set_uv_scale(const Vector4 &p_uv_scale) {
#ifdef REAL_T_IS_DOUBLE
				uv_scale[0] = p_uv_scale.x;
				uv_scale[1] = p_uv_scale.y;
				uv_scale[2] = p_uv_scale.z;
				uv_scale[3] = p_uv_scale.w;
#else
				Vector4 *uv_scale_vec4 = reinterpret_cast<Vector4 *>(uv_scale);
				*uv_scale_vec4 = p_uv_scale;
#endif
			}
		};

		static_assert(std::is_trivially_destructible_v<InstanceData>);
		static_assert(std::is_trivially_constructible_v<InstanceData>);

		UBO ubo;

		LocalVector<RID> uniform_buffers;
		LocalVector<RID> implementation_uniform_buffers;
		uint32_t used_uniform_buffer_count = 0;

		LightmapData lightmaps[MAX_LIGHTMAPS];
		RID lightmap_ids[MAX_LIGHTMAPS];
		bool lightmap_has_sh[MAX_LIGHTMAPS];
		bool lightmap_has_specular[MAX_LIGHTMAPS];
		uint32_t lightmaps_used = 0;
		uint32_t max_lightmaps;
		RID lightmap_buffer;

		MultiUmaBuffer<1u> instance_buffer[RENDER_LIST_MAX] = { MultiUmaBuffer<1u>("RENDER_LIST_OPAQUE"), MultiUmaBuffer<1u>("RENDER_LIST_MOTION"), MultiUmaBuffer<1u>("RENDER_LIST_ALPHA"), MultiUmaBuffer<1u>("RENDER_LIST_SECONDARY") };
		InstanceData *curr_gpu_ptr[RENDER_LIST_MAX] = {};

		LightmapCaptureData *lightmap_captures = nullptr;
		uint32_t max_lightmap_captures;
		RID lightmap_capture_buffer;

		RID voxelgi_ids[MAX_VOXEL_GI_INSTANCESS];
		uint32_t voxelgis_used = 0;

		bool used_screen_texture = false;
		bool used_normal_texture = false;
		bool used_depth_texture = false;
		bool used_sss = false;
		bool used_lightmap = false;
		bool used_opaque_stencil = false;

		struct ShadowPass {
			uint32_t element_from;
			uint32_t element_count;
			PassMode pass_mode;

			RID rp_uniform_set;
			float lod_distance_multiplier;
			float screen_mesh_lod_threshold;

			RID framebuffer;
			Rect2i rect;
			bool clear_depth;
			bool flip_cull;

			uint32_t uniform_buffer_index;
		};

		LocalVector<ShadowPass> shadow_passes;

		void grow_instance_buffer(RenderListType p_render_list, uint32_t p_req_element_count, bool p_append);
	} scene_state;

	static RenderForwardClustered *singleton;

	uint32_t _setup_environment(const RenderDataRD *p_render_data, bool p_no_fog, const Size2i &p_screen_size, const Size2 &p_viewport_size, const Color &p_default_bg_color, bool p_opaque_render_buffers = false, bool p_apply_alpha_multiplier = false, bool p_pancake_shadows = false);
	void _setup_voxelgis(const PagedArray<RID> &p_voxelgis);
	void _setup_lightmaps(const RenderDataRD *p_render_data, const PagedArray<RID> &p_lightmaps, const Transform3D &p_cam_transform);

	struct RenderElementInfo {
		enum { MAX_REPEATS = (1 << 20) - 1 };
		union {
			struct {
				uint32_t lod_index : 8;
				uint32_t uses_softshadow : 1;
				uint32_t uses_projector : 1;
				uint32_t uses_forward_gi : 1;
				uint32_t uses_lightmap : 1;

				// This value is not part of the sort key as there are no more available bits.
				uint32_t uses_lightmap_specular : 1;
			};
			uint32_t value;
		};
		uint32_t repeat;
	};

	static_assert(std::is_trivially_destructible_v<RenderElementInfo>);
	static_assert(std::is_trivially_constructible_v<RenderElementInfo>);

	/**
	 * Dispatches one render-list call to the direct or GDR indirect path.
	 *
	 * Purpose: Single boundary where the GDR indirect-draw stage switch is
	 * evaluated; keeps inner loops free of global mode checks and keeps the
	 * two rendering implementations separate.
	 * Parameters: p_draw_list - target draw list; p_framebuffer_Format -
	 * framebuffer format; p_params - render-list parameters; p_from_element /
	 * p_to_element - element range to render.
	 * Returns: Nothing.
	 * Side effects: Delegates to the selected implementation, which binds
	 * state, records draws and may request a redraw.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; one O(1) mode check per call.
	 * Limitations: The selected path remains fixed for the whole call.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags = 0>
	_FORCE_INLINE_ void _render_list_template(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_Format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element);
	void _render_list(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_Format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element);
	void _render_list_with_draw_list(RenderListParameters *p_params, RID p_framebuffer, BitField<RD::DrawFlags> p_draw_flags = RD::DRAW_DEFAULT_ALL, const Vector<Color> &p_clear_color_values = Vector<Color>(), float p_clear_depth_value = 0.0, uint32_t p_clear_stencil_value = 0, const Rect2 &p_region = Rect2());

	/**
	 * Fills per-element instance data for a render list.
	 *
	 * Purpose: Single boundary that selects the GPU GDR instance-preparation
	 * path or the original CPU path based on the stage switch, so the CPU
	 * implementation stays independent of GDR state.
	 * Parameters: p_render_list - target render list; p_render_info - optional
	 * render info counters to update; p_offset - first element offset for
	 * append fills (shadow passes); p_max_elements - number of elements to
	 * fill, or -1 for the whole list; p_update_buffer - whether the CPU path
	 * must flush the instance buffer after writing.
	 * Returns: Nothing.
	 * Side effects: Dispatches to the selected implementation, which writes
	 * instance data, element info/repeat counts and render-info counters.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) dispatch check; the selected path does the work.
	 * Limitations: The GPU path requires float `InstanceData` layouts and
	 * falls back to the CPU path in double-precision builds.
	 */
	void _fill_instance_data(RenderListType p_render_list, int *p_render_info = nullptr, uint32_t p_offset = 0, int32_t p_max_elements = -1, bool p_update_buffer = true);

	/**
	 * CPU implementation of per-element instance-data filling.
	 *
	 * Purpose: Preserves Godot's original per-element packing path as the
	 * exact reference and fallback when `gpu_instance_prep` is disabled.
	 * Parameters: p_render_list - target render list; p_render_info - optional
	 * render info counters; p_offset - first element offset for append fills;
	 * p_max_elements - element count or -1 for the whole list; p_update_buffer
	 * - whether to flush the dynamic instance buffer after writing.
	 * Returns: Nothing.
	 * Side effects: Writes instance data to the mapped dynamic buffer, updates
	 * element repeat counts/info and render info counters, may flush the buffer.
	 * Thread safety: Render-thread only.
	 * Performance: Original hot path; prefetches sorted elements and writes
	 * one packed InstanceData per element.
	 * Limitations: Requires `curr_gpu_ptr` mapping provided by
	 * `grow_instance_buffer()`; must not be used concurrently with GPU path on
	 * the same buffer without re-mapping.
	 */
	void _fill_instance_data_cpu(RenderListType p_render_list, int *p_render_info = nullptr, uint32_t p_offset = 0, int32_t p_max_elements = -1, bool p_update_buffer = true);
	void _fill_render_list(RenderListType p_render_list, const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi = false, bool p_using_opaque_gi = false, bool p_using_motion_pass = false, bool p_append = false);

	// GDR (Goddem GPU-Driven Rendering) indirect-draw batching. Items are built
	// for one _render_list_indirect call, then the indirect commands are uploaded
	// once before the items are replayed in order.

	/** One indexed multi-draw indirect command (20-byte std430-compatible layout). */
	struct GdrIndirectCommand {
		uint32_t index_count; ///< Indices per instance draw.
		uint32_t instance_count; ///< Instances to draw.
		uint32_t first_index; ///< First index in the bound index buffer (always 0 here).
		int32_t vertex_offset; ///< Signed base vertex added to each index.
		uint32_t first_instance; ///< First instance index used for push-constant base_index.
	};

	/** Bit flags describing how a queued GDR draw item must be submitted. */
	enum GdrDrawItemFlags {
		GDR_ITEM_INDIRECT_RUN = 1 << 0, ///< Item owns one or more indirect commands.
		GDR_ITEM_EMULATE_POINT_SIZE = 1 << 1, ///< Submit with point-size emulation (non-indexed).
		GDR_ITEM_MULTIMESH_INDIRECT = 1 << 2, ///< Use the multimesh indirect command buffer.
	};

	/**
	 * One draw queued during the GDR indirect render-list pass.
	 *
	 * Purpose: Captures the resolved state needed to replay a draw after all
	 * elements have been processed, allowing consecutive compatible elements
	 * to be merged into a single multi-draw indirect call.
	 * Parameters: N/A (plain data record).
	 * Returns: N/A.
	 * Side effects: None by itself; owned and consumed by the indirect path.
	 * Thread safety: Render-thread only; member scratch vectors are reused per
	 * render-list call and are not shared between threads.
	 * Performance: Kept compact and trivially copyable to avoid per-element
	 * allocations; push constants are stored by value for replay.
	 * Limitations: Only valid for the render-list call that built it.
	 */
	struct GdrDrawItem {
		RID pipeline_rd; ///< Resolved render pipeline (or invalid for ubershader fallback).
		RID vertex_array_rd; ///< Bound vertex array.
		RID index_array_rd; ///< Bound index array (invalid for non-indexed draws).
		RID material_uniform_set; ///< Material uniform set (may be invalid).
		RID xforms_uniform_set; ///< Instance transforms uniform set.
		RID multimesh_indirect_buffer; ///< Command buffer for multimesh indirect fallback.
		SceneState::PushConstant push_constant = {}; ///< Push constants captured for replay.
		uint32_t push_constant_size = 0; ///< Bytes of push_constant to upload.
		uint32_t base_vertex = 0; ///< Base vertex for direct fallback draws.
		uint32_t vertex_count = 0; ///< Vertex count for point-size-emulation draws.
		uint32_t instance_count = 0; ///< Instance count for fallback draws.
		uint32_t indirect_offset = 0; ///< Byte offset into multimesh_indirect_buffer.
		uint32_t indirect_first_command = 0; ///< First index in gdr_indirect_commands.
		uint32_t indirect_command_count = 0; ///< Number of merged indirect commands.
		uint8_t flags = 0; ///< Bitmask of GdrDrawItemFlags.
	};

	/**
	 * Resolved per-element state produced by the GDR indirect element helper.
	 *
	 * Purpose: Carries everything the queueing step needs from the setup and
	 * pipeline-resolution step, keeping _render_list_indirect small and
	 * avoiding a second cache lookup or material resolution.
	 * Parameters: N/A (plain data record).
	 * Returns: N/A.
	 * Side effects: None by itself; filled by _gdr_prepare_element_state().
	 * Thread safety: Render-thread only; stack-local to the element loop.
	 * Performance: Stack value with inline RIDs and push constants; no heap
	 * allocation.
	 * Limitations: Only valid for the element and render-list call that
	 * produced it.
	 */
	struct GdrElementState {
		RID pipeline_rd; ///< Resolved pipeline for fallback/ubershader paths.
		RID resolved_pipeline_rd; ///< Pipeline used for queued draw items.
		RID vertex_array_rd; ///< Bound vertex array.
		RID index_array_rd; ///< Bound index array (invalid for non-indexed).
		RID material_uniform_set; ///< Material uniform set (may be invalid).
		RID xforms_uniform_set; ///< Instance transforms uniform set.
		SceneState::PushConstant push_constant = {}; ///< Push constants with base_index set.
		uint32_t push_constant_size = 0; ///< Push-constant byte size.
		uint32_t base_vertex = 0; ///< Base vertex offset.
		uint32_t draw_index_count = 0; ///< Index count for indirect commands.
		uint32_t owner_flags_key = 0; ///< Cache key owner/flags bits.
		uint32_t map_version = 0; ///< Pipeline map version for cache validation.
		uint64_t mesh_cache_generation = 0; ///< Surface cache generation for cache validation.
		SceneShaderForwardClustered::ShaderData *shader = nullptr; ///< Resolved shader.
		void *mesh_surface = nullptr; ///< Opaque mesh surface pointer.
		bool pipeline_valid = false; ///< True when a pipeline was resolved.
		bool emulate_point_size = false; ///< Point-size emulation active.
		bool resolved_hit = false; ///< True when served from the surface cache.
		bool cacheable = false; ///< True when the surface cache may store this element.
		bool shared_vertex_array = false; ///< True when vertex array is shared/stable.
		bool ubershader = false; ///< True when the ubershader fallback pipeline was used.
		bool uses_time = false; ///< True when the shader uses TIME (redraw request).
	};

	/**
	 * Compact per-element resolved draw state for one opaque render-list pass.
	 *
	 * Purpose: Snapshots the validated per-surface resolved cache for every
	 * opaque element once per frame during descriptor building, so the depth
	 * and color render-list loops do not re-touch scattered surface objects or
	 * repeat cache validation for every element. Index array/count are already
	 * resolved for the element's current LOD.
	 * Parameters: N/A (plain data record).
	 * Returns: N/A.
	 * Side effects: None by itself; filled by _gdr_fill_opaque_bin_pass().
	 * Thread safety: Render-thread only; owned by RenderForwardClustered and
	 * rebuilt at the start of each opaque render-list fill.
	 * Performance: Kept compact and trivially copyable so the pass loops read
	 * sequential memory instead of scattered surface caches.
	 * Limitations: Only valid for the opaque render list; ineligible or stale
	 * entries carry GDR_BIN_FALLBACK and use the exact per-element resolver.
	 */
	struct GdrBinEntry {
		RID pipeline_rd; ///< Resolved render pipeline.
		RID vertex_array_rd; ///< Resolved vertex array.
		RID index_array_rd; ///< Index array for the element's current LOD.
		RID material_uniform_set; ///< Material uniform set (may be invalid).
		RID xforms_uniform_set; ///< Instance transforms uniform set.
		SceneShaderForwardClustered::MaterialData *material = nullptr; ///< Material for set_as_used().
		uint64_t pass_id = 0; ///< Cached pass identity to validate per pass call.
		uint32_t base_vertex = 0; ///< Base vertex offset for the command.
		uint32_t index_count = 0; ///< Index count for the current LOD.
		uint32_t push_constant_size = 0; ///< Push-constant byte size.
		uint32_t uv_offset = 0; ///< Cached push-constant uv_offset.
		uint32_t owner_flags = 0; ///< Cached owner flags including feedback bit.
		uint32_t color_pass_inclusion_mask = 0; ///< Cached color pass inclusion mask.
		uint8_t flags = 0; ///< Bitmask of GdrBinEntryFlags.
	};

	/** Bit flags describing a GdrBinEntry's state. */
	enum GdrBinEntryFlags {
		GDR_BIN_VALID = 1 << 0, ///< Entry was validated and may be used.
		GDR_BIN_SKIP = 1 << 1, ///< Element has zero instances and is skipped.
		GDR_BIN_USES_TIME = 1 << 2, ///< Cached shader uses TIME (redraw request).
		GDR_BIN_FEEDBACK_VALID = 1 << 3, ///< Cached material feedback RID was valid.
		GDR_BIN_FALLBACK = 1 << 4, ///< Element needs the generic per-element resolver.
	};

	/** Per-command template consumed by the GPU culling compute shader (32 bytes). */
	struct GdrCullCommandTemplate {
		uint32_t index_count; ///< Indices per instance draw.
		uint32_t instance_count; ///< CPU repeat/instance count before culling.
		uint32_t first_index; ///< First index (always 0 here).
		int32_t vertex_offset; ///< Signed base vertex.
		uint32_t first_instance; ///< First instance index for push-constant base_index.
		uint32_t element_index; ///< Render-list element index in the descriptor buffer.
		uint32_t repeat; ///< Element repeat count (groups > 1 stay visible).
		uint32_t pad; ///< Padding.
	};

	struct GdrRenderListCacheEntry;
	struct GdrCullUniformEntry;

	/** Scratch draw items for the current indirect render-list call (render thread only). */
	LocalVector<GdrDrawItem> gdr_draw_items;
	/** Scratch indirect commands for the current indirect render-list call (render thread only). */
	LocalVector<GdrIndirectCommand> gdr_indirect_commands;
	/** Scratch culling command templates for the current indirect render-list call (render thread only). */
	LocalVector<GdrCullCommandTemplate> gdr_cull_templates;
	/** True while building a cached stream that needs culling templates. */
	bool gdr_build_cull_templates = false;
	/** Per-call-slot reusable indirect command storage buffers. */
	LocalVector<RID> gdr_indirect_buffers;
	/** Capacities in bytes matching gdr_indirect_buffers. */
	LocalVector<uint32_t> gdr_indirect_buffer_capacities;
	/** Frame number for which gdr_indirect_call_index is valid. */
	uint64_t gdr_indirect_frame = UINT64_MAX;
	/** Monotonic render-list call counter within the current frame (buffer slot). */
	uint32_t gdr_indirect_call_index = 0;

	/**
	 * Returns whether the current render-list call should run the GDR indirect
	 * path instead of the direct path.
	 *
	 * Purpose: Selects the rendering implementation once at the render-list
	 * boundary, combining the stage switch, workload threshold and element
	 * range so inner loops do not re-evaluate global configuration.
	 * Parameters: p_from_element - first element index to render.
	 * p_to_element - one-past-last element index to render.
	 * Returns: true when the indirect implementation should run.
	 * Side effects: None.
	 * Thread safety: Render-thread only; reads GDR atomics and immutable
	 * parameters.
	 * Performance: O(1); called once per render-list call.
	 * Limitations: Returns false for empty ranges and for Auto mode below the
	 * 1,024-element threshold.
	 */
	bool _gdr_use_indirect_draw(uint32_t p_from_element, uint32_t p_to_element) const;

	/**
	 * Returns a storage buffer large enough for p_required_bytes in p_slot.
	 *
	 * Purpose: Reuses per-call-slot indirect command buffers across frames to
	 * avoid per-draw-list GPU allocations while allowing buffers to grow.
	 * Parameters: p_slot - buffer slot index (one per render-list call within
	 * a frame); p_required_bytes - minimum buffer size in bytes.
	 * Returns: A valid storage buffer RID with capacity >= p_required_bytes.
	 * Side effects: May append to gdr_indirect_buffers/capacities, free and
	 * recreate the buffer at p_slot when it is too small.
	 * Thread safety: Render-thread only; the buffer vectors are not locked.
	 * Performance: O(1) on the fast path; reallocates with 1.5x growth (min
	 * 4 KiB) only when capacity is insufficient.
	 * Limitations: Buffer contents are undefined after (re)creation; callers
	 * must upload before use. Must be called before draw-list submission.
	 */
	RID _gdr_get_indirect_buffer(uint32_t p_slot, uint32_t p_required_bytes);

	/**
	 * Resolves the material uniform set, shader and mesh surface for an element.
	 *
	 * Purpose: Shared by the direct and indirect render-list implementations
	 * so shadow/depth pass selection and debug draw-mode overrides stay
	 * identical between paths.
	 * Parameters: p_surf - surface cache being rendered; p_shadow_pass - true
	 * for shadow passes; r_material_uniform_set - output material set;
	 * r_shader - output shader data; r_mesh_surface - output opaque mesh
	 * surface pointer (null when the surface has no renderable geometry).
	 * Returns: Nothing.
	 * Side effects: Calls set_as_used() on the material in normal passes.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; branch chain on pass mode and debug draw mode.
	 * Limitations: Requires p_surf and its owner to be valid; must not be
	 * called after the surface cache is freed.
	 */
	template <PassMode p_pass_mode>
	_FORCE_INLINE_ void _resolve_element_material(const GeometryInstanceSurfaceDataCache *p_surf, bool p_shadow_pass, RID &r_material_uniform_set, SceneShaderForwardClustered::ShaderData *&r_shader, void *&r_mesh_surface) const;

	/**
	 * Builds the pipeline key, specialization and cull mode for an element.
	 *
	 * Purpose: Shared pipeline-key construction for the direct and indirect
	 * paths, keeping pass-mode/flags specialization and cull selection
	 * identical.
	 * Parameters: p_surf - surface cache; p_shader - resolved material/shadow
	 * shader for this element; p_params - render-list parameters;
	 * p_element_info - per-element flags/LOD; p_framebuffer_format - target
	 * framebuffer format; r_pipeline_key - output pipeline key (ubershader is
	 * reset to 0); r_specialization - output shader specialization;
	 * r_cull_mode - output polygon cull mode.
	 * Returns: Nothing.
	 * Side effects: May raise ERR_FAIL for invalid pass/view combinations
	 * (same as the original direct path).
	 * Thread safety: Render-thread only.
	 * Performance: Inline; called once per non-cached element.
	 * Limitations: Does not resolve the pipeline itself; callers must run the
	 * ubershader fallback loop.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	_FORCE_INLINE_ void _build_element_pipeline_key(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, const RenderListParameters *p_params, const RenderElementInfo &p_element_info, RenderingDevice::FramebufferFormatID p_framebuffer_format, SceneShaderForwardClustered::ShaderData::PipelineKey &r_pipeline_key, SceneShaderForwardClustered::ShaderSpecialization &r_specialization, RD::PolygonCullMode &r_cull_mode) const;

	/**
	 * Resolves the vertex array/format for an element, reporting base vertex
	 * and whether the array is a shared (frame-stable) pool.
	 *
	 * Purpose: Wraps MeshStorage's batched/legacy vertex lookup so both
	 * render-list paths and the GDR cacheability test use the same rules.
	 * Parameters: p_surf - surface cache; p_mesh_surface - opaque surface
	 * pointer; p_input_mask - shader input mask; p_motion_vectors - whether
	 * motion vectors are required; p_emulate_point_size - point-size emulation
	 * flag; r_vertex_array_rd - output vertex array; r_vertex_format - output
	 * vertex format; r_base_vertex - output base vertex offset;
	 * r_shared_vertex_array - output true when the array is shared/stable.
	 * Returns: Nothing.
	 * Side effects: May populate MeshStorage caches and allocate GPU arrays.
	 * Thread safety: Render-thread only.
	 * Performance: Inline hot path; delegates to MeshStorage lookups.
	 * Limitations: Errors out internally if mesh instance/surface ids are
	 * invalid.
	 */
	_FORCE_INLINE_ void _resolve_element_vertex_arrays(const GeometryInstanceSurfaceDataCache *p_surf, void *p_mesh_surface, uint64_t p_input_mask, bool p_motion_vectors, bool p_emulate_point_size, RID &r_vertex_array_rd, RD::VertexFormatID &r_vertex_format, uint32_t &r_base_vertex, bool &r_shared_vertex_array) const;

	/**
	 * Fills the multimesh/particles motion-vector offsets in push constants.
	 *
	 * Purpose: Shared push-constant setup for multimesh and particles owners;
	 * non-instanced owners get zero offsets.
	 * Parameters: p_surf - surface cache; r_push_constant - push constants to
	 * update in place.
	 * Returns: Nothing.
	 * Side effects: Queries MeshStorage/ParticlesStorage for offsets and
	 * writes them into r_push_constant.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; a short flag branch.
	 * Limitations: Requires owner data to be valid for multimesh/particles.
	 */
	_FORCE_INLINE_ void _update_motion_vector_offsets(const GeometryInstanceSurfaceDataCache *p_surf, SceneState::PushConstant &r_push_constant) const;

	/**
	 * Finalizes push-constant size and ubershader fields for a resolved pipeline.
	 *
	 * Purpose: Shared completion step after pipeline resolution so direct and
	 * indirect paths upload identical push constants.
	 * Parameters: p_pipeline_key - resolved key (ubershader selects the large
	 * layout); p_specialization - shader specialization; p_cull_mode - cull
	 * mode for ubershader constants; r_push_constant - push constants to
	 * update in place; r_push_constant_size - output byte size to upload.
	 * Returns: Nothing.
	 * Side effects: Writes ubershader fields into r_push_constant when needed.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; two branches.
	 * Limitations: Only call after the pipeline resolved successfully.
	 */
	_FORCE_INLINE_ void _finalize_push_constant(const SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, SceneState::PushConstant &r_push_constant, size_t &r_push_constant_size) const;

	/**
	 * Computes the instance count for a draw, including particle trail steps.
	 *
	 * Purpose: Shared instance-count calculation for direct draws and
	 * indirect fallback items.
	 * Parameters: p_surf - surface cache; p_element_info - element repeat
	 * count.
	 * Returns: Number of instances to draw.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; two branches.
	 * Limitations: Particle trail owners must have a non-zero trail_steps.
	 */
	_FORCE_INLINE_ uint32_t _compute_draw_instance_count(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info) const;

	/**
	 * Computes the 64-bit pass identity used by the GDR resolved-state cache.
	 *
	 * Purpose: Distinguishes render passes that can reuse resolved draw state
	 * from passes that cannot (pass mode, color flags, framebuffer, cull and
	 * specialization settings).
	 * Parameters: p_framebuffer_format - target framebuffer format;
	 * p_params - render-list parameters.
	 * Returns: Hash identifying the pass configuration.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: ~12 murmur3 mixes; called once per indirect render-list
	 * call.
	 * Limitations: Collisions would only cause an extra cache miss, never
	 * incorrect reuse, because all key fields are also compared.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	uint64_t _gdr_compute_pass_id(RenderingDevice::FramebufferFormatID p_framebuffer_format, const RenderListParameters *p_params) const;


	/**
	 * Looks up or creates the indirect pipeline for a pipeline key using the
	 * shared GDR pipeline cache.
	 *
	 * Purpose: Centralizes the direct-mapped shared cache and per-surface
	 * two-entry cache so thousands of instances of the same surface resolve
	 * the pipeline once.
	 * Parameters: p_surf - surface cache owning the per-surface entries;
	 * p_shader - shader data; p_pipeline_key - key to resolve (ubershader
	 * field is advanced by the fallback loop); p_specialization - shader
	 * specialization; p_cull_mode - polygon cull mode; p_emulate_point_size
	 * - emulation flag passed to vertex lookup; p_mesh_surface - opaque
	 * surface; r_pipeline_rd - output resolved pipeline; r_resolved_pipeline_rd
	 * - output pipeline for the resolved key (including cached hits);
	 * r_vertex_array_rd - output vertex array; r_base_vertex - output base
	 * vertex; r_shared_vertex_array - output whether the array is shared;
	 * r_ubershader - output whether the resolved pipeline is the ubershader
	 * fallback.
	 * Returns: true when a valid pipeline was resolved; false on failure.
	 * Side effects: May update the per-surface and thread-local shared
	 * pipeline caches; may allocate GPU pipelines/vertex arrays.
	 * Thread safety: Render-thread only; the shared cache is thread_local.
	 * Performance: Hot path on cache miss; direct-mapped O(1) shared cache
	 * hit after the first instance per shader/pipeline.
	 * Limitations: Caller must not cache the resolved state when
	 * r_ubershader is true.
	 */
	bool _gdr_resolve_pipeline_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, bool p_emulate_point_size, void *p_mesh_surface, RID &r_pipeline_rd, RID &r_resolved_pipeline_rd, RID &r_vertex_array_rd, uint32_t &r_base_vertex, bool &r_shared_vertex_array, bool &r_ubershader);

	/**
	 * Appends one indirect-capable element to the GDR draw list, merging it
	 * into the previous indirect run when the draw state matches.
	 *
	 * Purpose: Builds multi-draw indirect command runs for eligible elements
	 * while preserving render order.
	 * Parameters: p_pipeline_rd - resolved pipeline; p_vertex_array_rd,
	 * p_index_array_rd - bound arrays; p_material_uniform_set,
	 * p_xforms_uniform_set - bound uniform sets; p_push_constant - base push
	 * constants with per-instance fields cleared; p_push_constant_size -
	 * byte size; p_base_vertex - base vertex; p_draw_index_count - index
	 * count; p_instance_count - instance count; p_first_instance - push
	 * constant base_index for the command.
	 * Returns: Nothing.
	 * Side effects: Appends to gdr_indirect_commands and/or gdr_draw_items.
	 * Thread safety: Render-thread only; scratch vectors are per renderer.
	 * Performance: O(1); compares against the last item only.
	 * Limitations: Caller must have verified the element is eligible
	 * (indexed, single-instance, non-multimesh/particles/indirect).
	 */
	void _gdr_append_indirect_item(const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_draw_index_count, uint32_t p_instance_count, uint32_t p_first_instance, uint32_t p_element_index, uint32_t p_repeat, bool p_is_multimesh = false);

	/**
	 * Appends a non-indirect fallback draw item to the GDR draw list.
	 *
	 * Purpose: Preserves exact draw semantics for elements that cannot use
	 * multi-draw indirect (multimesh, particles, point-size emulation,
	 * non-indexed or multi-instance draws).
	 * Parameters: p_pipeline_rd, p_vertex_array_rd, p_index_array_rd,
	 * p_material_uniform_set, p_xforms_uniform_set - resolved state;
	 * p_push_constant, p_push_constant_size - push constants; p_base_vertex -
	 * base vertex; p_vertex_count - vertex count; p_instance_count - instance
	 * count; p_flags - GdrDrawItemFlags; p_multimesh_indirect_buffer,
	 * p_indirect_offset - multimesh indirect command source when flagged.
	 * Returns: Nothing.
	 * Side effects: Appends to gdr_draw_items.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); one push_back.
	 * Limitations: Flags must match the provided data (multimesh indirect
	 * buffer valid when GDR_ITEM_MULTIMESH_INDIRECT is set).
	 */
	void _gdr_append_fallback_item(const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_vertex_count, uint32_t p_instance_count, uint8_t p_flags, const RID &p_multimesh_indirect_buffer, uint32_t p_indirect_offset);

	/**
	 * Binds pipeline, geometry and uniform state for one queued GDR draw item.
	 *
	 * Purpose: Deduplicates redundant bind calls between consecutive items in
	 * the indirect replay loop.
	 * Parameters: p_draw_list - target draw list; p_item - item to bind;
	 * p_prev_pipeline_rd, p_prev_vertex_array_rd, p_prev_index_array_rd,
	 * p_prev_material_uniform_set, p_prev_xforms_uniform_set - last bound
	 * state, updated in place.
	 * Returns: Nothing.
	 * Side effects: Emits RenderingDevice bind commands and updates the
	 * previous-state trackers.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); avoids redundant binds for repeated state.
	 * Limitations: The material and transforms uniform sets are validated
	 * before binding.
	 */
	void _gdr_bind_draw_item_state(RenderingDevice::DrawListID p_draw_list, const GdrDrawItem &p_item, RID &p_prev_pipeline_rd, RID &p_prev_vertex_array_rd, RID &p_prev_index_array_rd, RID &p_prev_material_uniform_set, RID &p_prev_xforms_uniform_set);

	/**
	 * Uploads queued indirect commands and replays all queued GDR draw items.
	 *
	 * Purpose: Performs the single command-buffer upload and ordered replay
	 * (merged multi-draw indirect runs, single indirect draws and exact
	 * fallback draws) for an indirect render-list call.
	 * Parameters: p_draw_list - target draw list; p_buffer_slot - reusable
	 * indirect buffer slot.
	 * Returns: Nothing.
	 * Side effects: Uploads gdr_indirect_commands to a storage buffer and
	 * records bind/draw commands into p_draw_list.
	 * Thread safety: Render-thread only.
	 * Performance: One buffer upload per call; replay is linear in queued
	 * items.
	 * Limitations: Must be called after the element loop and before the
	 * draw list is submitted; no-op when no items were queued.
	 */
	void _gdr_upload_and_submit(RenderingDevice::DrawListID p_draw_list, uint32_t p_buffer_slot);

	/**
	 * Uploads an indirect command array into a per-call slot buffer.
	 *
	 * Purpose: Shared host upload for the non-culled Stage 1 path and the
	 * CPU-command fallback of the GPU-culled path.
	 * Parameters: p_buffer_slot - reusable indirect buffer slot; p_commands -
	 * command array to upload; r_indirect_buffer - output buffer RID.
	 * Returns: Nothing.
	 * Side effects: May grow/recreate the slot buffer and uploads commands.
	 * Thread safety: Render-thread only.
	 * Performance: One buffer_update when commands are non-empty.
	 * Limitations: Commands must be valid GdrIndirectCommand entries.
	 */
	void _gdr_upload_command_array(uint32_t p_buffer_slot, const LocalVector<GdrIndirectCommand> &p_commands, RID &r_indirect_buffer);

	/**
	 * Replays a cached or freshly built GDR draw-item list.
	 *
	 * Purpose: Shared submission for cached render-list streams and the
	 * non-cached Stage 1 path, with optional GPU-culling indirect mode.
	 * Parameters: p_draw_list - target draw list; p_items - draw items to
	 * replay; p_indirect_buffer - uploaded/GPU-generated command buffer;
	 * p_force_indirect - submit every indirect run via draw_indirect (used
	 * when GPU culling writes instance counts into the buffer).
	 * Returns: Nothing.
	 * Side effects: Emits bind and draw commands into p_draw_list.
	 * Thread safety: Render-thread only.
	 * Performance: Linear in queued items; deduplicates binds.
	 * Limitations: p_indirect_buffer must be valid when any item needs it.
	 */
	void _gdr_submit_draw_items(RenderingDevice::DrawListID p_draw_list, const LocalVector<GdrDrawItem> &p_items, const RID &p_indirect_buffer, bool p_force_indirect);

	/**
	 * Returns whether the GPU culling stage and its prerequisite stages are
	 * enabled for this build, independent of scene stability.
	 *
	 * Purpose: Separates stage configuration checks from the adaptive scene
	 * stability guard used by RendererSceneCull and the render-list cache.
	 * Parameters: None.
	 * Returns: true in float builds when culling, indirect draw and instance
	 * prep stages are enabled.
	 * Side effects: None.
	 * Thread safety: Render-thread only; reads GDR atomics.
	 * Performance: O(1).
	 * Limitations: Does not apply Auto-mode thresholds or stability checks.
	 */
	bool _gdr_culling_stage_ready() const;

	/**
	 * Returns whether the GPU culling path should run for a render-list call.
	 *
	 * Purpose: Single boundary decision combining the stage switch, required
	 * prerequisite stages (instance prep and indirect draw), float-build
	 * support and the Auto-mode workload threshold.
	 * Parameters: p_element_count - number of elements in the render-list call.
	 * Returns: true when GPU culling and the persistent command stream may run.
	 * Side effects: None.
	 * Thread safety: Render-thread only; reads GDR atomics.
	 * Performance: O(1); called once per render-list call.
	 * Limitations: Returns false for empty calls and double-precision builds.
	 */
	bool _gdr_use_gpu_culling(uint32_t p_element_count) const;

	/**
	 * Returns whether GPU LOD selection is available for the current view.
	 *
	 * Purpose: Single gate combining the gpu_lod stage switch, float-build
	 * support, the culling/spatial prerequisites and the perspective-camera
	 * requirement shared with mesh_surface_get_lod().
	 * Parameters: None (reads GDR atomics and the per-fill camera flag).
	 * Returns: true when GPU LOD profiles may replace CPU index-range selection.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Orthogonal cameras and disabled prerequisite stages fall
	 * back to the exact CPU LOD path.
	 */
	bool _gdr_gpu_lod_ready() const;

	/**
	 * Returns whether one surface cache element is safe for GPU LOD selection.
	 *
	 * Purpose: Conservatively verifies that an element whose mesh surface has
	 * generated LODs will take the indirect command stream path (single
	 * instance, no multimesh/particles/indirect multimesh, no emulated point
	 * size, combined index array available) so GPU-selected LOD replaces the
	 * only CPU-LOD-dependent draw state.
	 * Parameters: p_surface - surface cache element to test (non-const; caches
	 * the policy key/result on the cache).
	 * Returns: true when the element may participate in a GPU-LOD list.
	 * Side effects: Updates the surface cache's cached policy key/result.
	 * Thread safety: Render-thread only.
	 * Performance: Cached key compare on the hot path; recomputes only when
	 * the surface/shader/owner policy inputs change.
	 * Limitations: Returns false for unsupported/fallback element types,
	 * which disables GPU LOD for the whole render list.
	 */
	bool _gdr_gpu_lod_element_safe(GeometryInstanceSurfaceDataCache *p_surface);

	/**
	 * Maps render-list parameter element storage to a render-list slot.
	 *
	 * Purpose: Lets the indirect path find its persistent command cache and
	 * descriptor buffer from the pointer-based RenderListParameters.
	 * Parameters: p_params - current render-list parameters.
	 * Returns: RenderListType index, or -1 when the elements do not belong to
	 * a known render list.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Four pointer comparisons.
	 * Limitations: Only matches the renderer's own render_list[] storage.
	 */
	int _gdr_find_render_list_type(const RenderListParameters *p_params) const;

	/**
	 * Fills the GDR culling frustum planes on render-list parameters.
	 *
	 * Purpose: Captures the main-view camera frustum once per pass so the GPU
	 * culling compute shader can test instance AABBs without touching render
	 * data later in the draw submission path.
	 * Parameters: p_params - parameters to fill; p_projection - camera
	 * projection; p_transform - camera world transform.
	 * Returns: Nothing.
	 * Side effects: Writes gdr_frustum_planes and gdr_frustum_valid.
	 * Thread safety: Render-thread only.
	 * Performance: One projection-plane extraction per main pass.
	 * Limitations: Leaves gdr_frustum_valid false when the projection does not
	 * produce exactly six planes.
	 */
	void _gdr_fill_render_list_frustum(RenderListParameters *p_params, const Projection &p_projection, const Transform3D &p_transform) const;

	/**
	 * Finds or allocates a persistent render-list command cache entry.
	 *
	 * Purpose: Reuses a cached draw-item/command/template stream across frames
	 * when the render-list layout and pass identity are unchanged.
	 * Parameters: p_render_list - render-list slot; p_params - current
	 * parameters; p_pass_id - current pass identity; p_from_element /
	 * p_to_element - element range of the call; p_signature - render-list
	 * layout signature; p_state_generation - global structural generation.
	 * Returns: Cache entry pointer; valid is true on a hit and false when the
	 * caller must rebuild it.
	 * Side effects: May allocate/reuse a cache slot and invalidate stale data.
	 * Thread safety: Render-thread only.
	 * Performance: Linear scan of at most four entries per render list.
	 * Limitations: Only used for opaque/motion/alpha lists.
	 */
	GdrRenderListCacheEntry *_gdr_get_render_list_cache(int p_render_list, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element, uint64_t p_signature, uint64_t p_state_generation);

	/**
	 * Ensures a cache entry has a GPU template buffer large enough.
	 *
	 * Purpose: Keeps the persistent per-cache-entry command template buffer
	 * alive across frames so GPU culling can read it without re-uploading.
	 * Parameters: r_entry - cache entry; p_count - required template count.
	 * Returns: true when the buffer is valid and large enough.
	 * Side effects: May free/recreate the buffer, invalidate culling uniform
	 * sets that referenced the old buffer and bump template_generation.
	 * Thread safety: Render-thread only.
	 * Performance: Early-out on capacity hit.
	 * Limitations: Count must be > 0.
	 */
	bool _gdr_ensure_cull_template_buffer(GdrRenderListCacheEntry &r_entry, uint32_t p_count);

	/**
	 * Uploads cached command templates into the entry's persistent buffer.
	 *
	 * Purpose: Pushes CPU-built templates once per cache rebuild.
	 * Parameters: r_entry - cache entry with templates populated.
	 * Returns: Nothing.
	 * Side effects: Calls buffer_update and bumps template_generation.
	 * Thread safety: Render-thread only.
	 * Performance: One upload on cache rebuild only.
	 * Limitations: Requires _gdr_ensure_cull_template_buffer() to succeed.
	 */
	void _gdr_upload_cull_templates(GdrRenderListCacheEntry &r_entry);

	/**
	 * Returns a cached compute uniform set for GPU culling.
	 *
	 * Purpose: Binds instance metadata, element descriptors, command templates,
	 * GPU LOD profiles and the output command buffer without recreating
	 * uniform sets per frame.
	 * Parameters: p_render_list - render-list slot; p_template_buffer - GPU
	 * template buffer; p_template_generation - template generation; p_output_buffer
	 * - output command buffer.
	 * Returns: Valid uniform set RID, or an invalid RID on failure.
	 * Side effects: May create a new uniform set and prune stale entries.
	 * Thread safety: Render-thread only.
	 * Performance: Linear scan of a small cache; O(1) on hit.
	 * Limitations: Requires prep buffers and descriptor buffer for the list.
	 */
	RID _gdr_get_cull_uniform_set(int p_render_list, const RID &p_template_buffer, uint64_t p_template_generation, const RID &p_output_buffer);

	/**
	 * Frees a cached culling uniform set if still owned.
	 *
	 * Purpose: Safely releases culling uniform sets whose RID may already have
	 * been auto-freed when a bound buffer was freed.
	 * Parameters: r_uniform_set - uniform set RID to free and clear.
	 * Returns: Nothing.
	 * Side effects: Calls RenderingDevice::free_rid when still valid.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Only for sets created by _gdr_get_cull_uniform_set().
	 */
	void _gdr_free_cull_uniform_set(RID &r_uniform_set);

	/**
	 * Dispatches the GPU culling compute pass for one cached command stream.
	 *
	 * Purpose: Reads persistent metadata/descriptors/templates/profiles and
	 * writes the per-frame indirect command buffer with culled instance counts
	 * and (when GPU LOD is active for the list) per-element index range/LOD
	 * selection.
	 * Parameters: p_render_list - render-list slot; r_entry - cache entry;
	 * p_params - render-list parameters with frustum planes, camera origin and
	 * LOD thresholds; p_output_buffer - destination indirect command buffer.
	 * Returns: true when compute was recorded; false when the caller must
	 * fall back to uploading CPU commands.
	 * Side effects: Records a compute dispatch and invalidates dependent state.
	 * Thread safety: Render-thread only.
	 * Performance: One dispatch per cached render-list pass; O(1) CPU.
	 * Limitations: Requires valid template/uniform/profile buffers and frustum
	 * planes.
	 */
	bool _gdr_dispatch_cull(int p_render_list, GdrRenderListCacheEntry &r_entry, const RenderListParameters *p_params, const RID &p_output_buffer);

	/**
	 * Builds the GDR indirect draw list for a render-list range.
	 *
	 * Purpose: Runs the per-element resolved-state loop and fills the scratch
	 * draw items, indirect commands and cull templates; shared by the cached
	 * and non-cached indirect paths.
	 * Parameters: p_framebuffer_format - target framebuffer format;
	 * p_params - render-list parameters; p_pass_id - current pass identity;
	 * p_from_element / p_to_element - element range.
	 * Returns: true when any drawn shader uses TIME and a redraw is needed.
	 * Side effects: Populates gdr_draw_items, gdr_indirect_commands and
	 * gdr_cull_templates; may update per-surface resolved caches.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; identical work to the original Stage 1 loop.
	 * Limitations: Scratch vectors are cleared by the caller.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	bool _gdr_build_indirect_render_list(RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element);

	/**
	 * Reports whether the opaque command-bin stage can run.
	 *
	 * Purpose: Single capability/switch gate for the compact opaque bin path.
	 * It requires the command-bin stage plus indirect draw and instance prep
	 * (the descriptor build supplies per-element LOD/instance data), and is
	 * supported only in float builds.
	 * Parameters: None.
	 * Returns: true when the stage switch and prerequisites are active.
	 * Side effects: None.
	 * Thread safety: Render-thread only; reads GDR atomics.
	 * Performance: O(1); called once per descriptor build and render-list call.
	 * Limitations: Double-precision builds always return false and use the
	 * existing per-element resolver.
	 */
	bool _gdr_command_bins_ready() const;

	class GeometryInstanceForwardClustered;

	/**
	 * Reports whether the GPU spatial bounds stage can run.
	 *
	 * Purpose: Gates the GPU world-AABB computation and its use by the GPU
	 * culling shader on the stage switch, the culling stage prerequisites
	 * (indirect draw + instance prep) and float-build support.
	 * Parameters: None.
	 * Returns: true when the spatial stage switch and prerequisites are active.
	 * Side effects: None.
	 * Thread safety: Render-thread only; reads GDR atomics.
	 * Performance: O(1); called once per frame/fill boundary.
	 * Limitations: Double-precision builds always return false.
	 */
	bool _gdr_spatial_stage_ready() const;

	/**
	 * Queues an instance's local AABB for the GPU spatial bounds upload.
	 *
	 * Purpose: Stages per-frame bounds changes directly as GdrDirtyBounds
	 * records while GPU spatial bounds tracking is active so skinned-mesh AABB
	 * changes reach the GPU without a full instance metadata upload or a
	 * second scattered instance lookup.
	 * Parameters: p_instance - instance whose local AABB changed.
	 * Returns: Nothing.
	 * Side effects: Appends a GdrDirtyBounds entry to gdr_dirty_bounds_upload
	 * when valid; the upload array is cleared after the spatial dispatch.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) record write from the hot instance already in cache.
	 * Limitations: No-op before the instance has a GDR id.
	 */
	void _gdr_queue_bounds_dirty(GeometryInstanceForwardClustered *p_instance);

	/**
	 * Queues every live instance's current local AABB for upload.
	 *
	 * Purpose: Seeds GPU local AABBs when spatial bounds tracking becomes
	 * active (e.g. after a stable layout enables GPU culling), so the spatial
	 * pass has valid input bounds for all instances.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Appends all live instance ids to gdr_dirty_bounds_ids.
	 * Thread safety: Render-thread only.
	 * Performance: Linear in live instance count; rare transition only.
	 * Limitations: Requires the owner table to be current.
	 */
	void _gdr_queue_all_bounds_dirty();

	/**
	 * Collects dirty local-AABB entries into the upload array.
	 *
	 * Purpose: Appends entries for seeded instance ids (spatial activation) to
	 * the pre-staged GdrDirtyBounds upload array and clears the id list.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Appends seeded entries to gdr_dirty_bounds_upload and
	 * clears gdr_dirty_bounds_ids.
	 * Thread safety: Render-thread only.
	 * Performance: Linear in seeded ids only; steady-state direct entries skip
	 * this path entirely.
	 * Limitations: Caller must have ensured dirty bounds buffer capacity.
	 */
	void _gdr_collect_dirty_bounds();

	/**
	 * Invalidates the opaque command bins before a new render-list fill.
	 *
	 * Purpose: Ensures stale bins from a previous frame cannot be used when the
	 * opaque list is rebuilt by a path that does not populate them.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Clears gdr_bin_available for both pass slots.
	 * Thread safety: Render-thread only.
	 * Performance: Two boolean stores.
	 * Limitations: Must be called at the start of each non-append opaque fill.
	 */
	void _gdr_reset_opaque_bins();

	/**
	 * Resizes and arms the opaque command bins for a full-list build.
	 *
	 * Purpose: Prepares per-element bin storage and validity flags before the
	 * descriptor loop fills entries for the current opaque render list.
	 * Parameters: p_element_total - number of opaque elements in this fill.
	 * Returns: Nothing.
	 * Side effects: Resizes gdr_bin_entries for both passes, sets availability,
	 * and disables the bins in debug draw modes.
	 * Thread safety: Render-thread only.
	 * Performance: Two vector resizes per frame; no per-element work here.
	 * Limitations: Only call for the opaque list at element offset 0.
	 */
	void _gdr_prepare_opaque_bins(uint32_t p_element_total);

	/**
	 * Fills one pass slot of an opaque element's bin entry from its template.
	 *
	 * Purpose: Replaces the per-element resolved-cache validation with a single
	 * folded validation-key compare against the surface's compact per-pass
	 * template, then copies the template's static draw fields and resolves only
	 * the LOD-dependent index array/count. Stale or ineligible elements are
	 * marked for the exact generic per-element resolver.
	 * Parameters: p_surface - opaque surface cache; p_element_info - element
	 * flags/LOD; p_pass_index - 0 color, 1 depth; r_entry - entry to fill.
	 * Returns: Nothing.
	 * Side effects: Writes r_entry (VALID, SKIP or FALLBACK).
	 * Thread safety: Render-thread only.
	 * Performance: One 64-byte template line read and one validation key
	 * compare; only the LOD index array/count are resolved per frame.
	 * Limitations: Mirrors the eligibility and validation rules of
	 * _gdr_try_fast_cached_element(); any mismatch falls back for that pass.
	 */
	void _gdr_fill_opaque_bin_pass(const GeometryInstanceSurfaceDataCache *p_surface, const RenderElementInfo &p_element_info, int p_pass_index, GdrBinEntry &r_entry);

	/**
	 * Fills both pass slots of an opaque element's bin entry.
	 *
	 * Purpose: Handles empty-element skipping and delegates color/depth bin
	 * filling so the descriptor loop stays compact.
	 * Parameters: p_surface - opaque surface cache; p_element_info - element
	 * flags/LOD; p_index - element index in the bin arrays.
	 * Returns: Nothing.
	 * Side effects: Writes both bin entries, marking ineligible elements with
	 * GDR_BIN_FALLBACK for the generic per-element resolver.
	 * Thread safety: Render-thread only.
	 * Performance: Two template validations on the descriptor hot path.
	 * Limitations: Must be called after gdr_bin_entries were resized.
	 */
	void _gdr_fill_opaque_bin_entries(const GeometryInstanceSurfaceDataCache *p_surface, const RenderElementInfo &p_element_info, uint32_t p_index);

	/**
	 * Builds indirect commands/draw items from the compact opaque bins.
	 *
	 * Purpose: Replaces the per-element surface-resolved loop for opaque depth
	 * and color passes when the bins are complete, falling back per element to
	 * the exact generic resolver for ineligible or stale entries, while
	 * preserving exact merge/replay semantics.
	 * Parameters: p_framebuffer_format - target framebuffer format; p_params -
	 * render-list parameters; p_pass_id - current pass identity;
	 * p_from_element / p_to_element - element range; r_should_request_redraw -
	 * set when any drawn shader uses TIME.
	 * Returns: true when the command stream was produced; false when the caller
	 * must clear scratch vectors and use the per-element resolver for the list.
	 * Side effects: Appends to gdr_draw_items/gdr_indirect_commands, marks
	 * materials used and writes r_should_request_redraw.
	 * Thread safety: Render-thread only.
	 * Performance: Linear over compact bin entries; only fallback elements touch
	 * surface pointers.
	 * Limitations: Opaque list only, full range, PASS_MODE_COLOR or
	 * PASS_MODE_DEPTH only.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	bool _gdr_build_indirect_render_list_from_bins(RenderingDevice::FramebufferFormatID p_framebuffer_format, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_from_element, uint32_t p_to_element, bool &r_should_request_redraw);

	/**
	 * Submits a cached or freshly built GDR render list with optional GPU culling.
	 *
	 * Purpose: Handles cache upload, GPU cull/LOD dispatch, command buffer
	 * fallback and replay so _render_list_indirect stays small.
	 * Parameters: p_draw_list - target draw list; p_params - render-list
	 * parameters; r_entry - cache entry holding the stream; p_buffer_slot -
	 * per-call indirect buffer slot; p_gpu_cull - whether to dispatch culling;
	 * p_gpu_lod - true when the stream selects LOD on the GPU (requires the
	 * culling dispatch to succeed; returns false so the caller can fall back
	 * to the exact non-cached path when it cannot run).
	 * Returns: true when the list was submitted or had no draws; false when a
	 * GPU-LOD stream could not dispatch its culling compute.
	 * Side effects: Uploads templates/commands, dispatches compute and records
	 * draw commands unless returning false.
	 * Thread safety: Render-thread only.
	 * Performance: On cache hit skips the per-element CPU loop entirely.
	 * Limitations: p_gpu_cull requires valid frustum planes and templates.
	 */
	bool _gdr_submit_cached_render_list(RenderingDevice::DrawListID p_draw_list, RenderListParameters *p_params, GdrRenderListCacheEntry &r_entry, uint32_t p_buffer_slot, bool p_gpu_cull, bool p_gpu_lod);

	/**
	 * Direct (original Forward+) render-list implementation.
	 *
	 * Purpose: Preserves Godot's direct per-element draw submission path
	 * unchanged when GDR indirect rendering is disabled or ineligible.
	 * Parameters: p_draw_list - target draw list; p_framebuffer_format -
	 * framebuffer format; p_params - render-list parameters; p_from_element /
	 * p_to_element - element range to render.
	 * Returns: Nothing.
	 * Side effects: Binds state and records draw commands; may request a
	 * redraw when TIME-using shaders are drawn.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; template-specialized on pass mode and color
	 * flags to keep pass-mode branches compile-time.
	 * Limitations: None; direct path is the reference implementation and
	 * fallback for every GDR stage.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	void _render_list_direct(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element);

	/**
	 * Indirect (GDR) render-list implementation.
	 *
	 * Purpose: Resolves per-element draw state (with the GDR resolved-state
	 * cache and shared pipeline cache), queues indirect commands or exact
	 * fallback items, and submits them in render order with one indirect
	 * command upload.
	 * Parameters: p_draw_list - target draw list; p_framebuffer_format -
	 * framebuffer format; p_params - render-list parameters; p_from_element /
	 * p_to_element - element range to render.
	 * Returns: Nothing.
	 * Side effects: Populates scratch vectors, may update caches, uploads
	 * indirect commands and records draws; may request a redraw when
	 * TIME-using shaders are drawn.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; benefits from resolved-state and shared pipeline
	 * cache hits; falls back to direct draws for ineligible elements.
	 * Limitations: Selected only when _gdr_use_indirect_draw() returns true;
	 * output must match the direct path exactly.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	void _render_list_indirect(RenderingDevice::DrawListID p_draw_list, RenderingDevice::FramebufferFormatID p_framebuffer_format, RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element);

	HashMap<Size2i, RID> sdfgi_framebuffer_size_cache;

	struct GeometryInstanceData;
	class GeometryInstanceForwardClustered;

	struct GeometryInstanceLightmapSH {
		Color sh[9];
	};

	// Cached data for drawing surfaces
	struct GeometryInstanceSurfaceDataCache {
		enum {
			FLAG_PASS_DEPTH = 1,
			FLAG_PASS_OPAQUE = 2,
			FLAG_PASS_ALPHA = 4,
			FLAG_PASS_SHADOW = 8,
			FLAG_USES_SHARED_SHADOW_MATERIAL = 128,
			FLAG_USES_SUBSURFACE_SCATTERING = 2048,
			FLAG_USES_SCREEN_TEXTURE = 4096,
			FLAG_USES_DEPTH_TEXTURE = 8192,
			FLAG_USES_NORMAL_TEXTURE = 16384,
			FLAG_USES_DOUBLE_SIDED_SHADOWS = 32768,
			FLAG_USES_PARTICLE_TRAILS = 65536,
			FLAG_USES_MOTION_VECTOR = 131072,
			FLAG_USES_STENCIL = 262144,
		};

		union {
			struct {
				uint64_t sort_key1;
				uint64_t sort_key2;
			};
			struct {
				// Needs to be grouped together to be used in RenderElementInfo, as the value is masked directly.
				uint64_t lod_index : 8;
				uint64_t uses_softshadow : 1;
				uint64_t uses_projector : 1;
				uint64_t uses_forward_gi : 1;
				uint64_t uses_lightmap : 1;
				// "uses_lightmap_specular" is excluded as there are no more available bits.

				// Sorted based on optimal order for respecting priority and reducing the amount of rebinding of shaders, materials,
				// and geometry. This current order was found to be the most optimal in large projects. If you wish to measure
				// differences, refer to RenderingDeviceGraph and the methods available to print statistics for draw lists.
				uint64_t depth_layer : 4;
				uint64_t surface_index : 8;
				uint64_t geometry_id : 32;
				uint64_t material_id_hi : 8;

				uint64_t material_id_lo : 24;
				uint64_t shader_id : 32;
				uint64_t priority : 8;
			};
		} sort;

		RSE::PrimitiveType primitive = RSE::PRIMITIVE_MAX;
		uint32_t flags = 0;
		uint32_t surface_index = 0;
		bool uses_lightmap_specular = false;
		uint32_t color_pass_inclusion_mask = 0;

		void *surface = nullptr;
		bool uses_compressed_attributes = false;
		AABB compressed_aabb;
		Vector4 compressed_uv_scale;
		RID material_uniform_set;
		SceneShaderForwardClustered::ShaderData *shader = nullptr;
		SceneShaderForwardClustered::MaterialData *material = nullptr;

		// Small per-surface cache of recently resolved pipelines. The color and
		// motion/alpha passes revisit the same surface with a different pass-mode
		// hash every frame, so two entries cover the alternating passes without a
		// red-black-tree lookup in pipeline_hash_map.
		struct PipelineCacheEntry {
			SceneShaderForwardClustered::ShaderData *shader = nullptr;
			uint32_t hash = 0;
			uint32_t map_version = 0;
			RID pipeline_rd;
		};
		mutable PipelineCacheEntry pipeline_cache[2];

		// GDR resolved draw state, valid for a specific pass configuration and
		// per-instance render flags. Shared vertex arrays (M4 batched pool and
		// static mesh surfaces) let the per-instance state stay valid across
		// frames; legacy per-instance vertex arrays opt out via
		// shared_vertex_array == false.
		struct GdrResolvedCache {
			bool valid = false;
			bool shared_vertex_array = false;
			bool uses_time = false;
			uint64_t pass_id = 0;
			uint64_t mesh_cache_generation = 0;
			uint32_t element_info_value = 0;
			uint32_t owner_flags = 0;
			uint32_t map_version = 0;
			SceneShaderForwardClustered::ShaderData *shader = nullptr;
			void *mesh_surface = nullptr;
			RID material_uniform_set;
			RID xforms_uniform_set;
			RID vertex_array_rd;
			RID index_array_rd;
			RID pipeline_rd;
			uint32_t uv_offset = 0; ///< Cached push-constant uv_offset (other push-constant fields are always zeroed for cached state).
			uint32_t push_constant_size = 0;
			uint32_t base_vertex = 0;
			uint32_t index_count = 0;
		};
		mutable GdrResolvedCache gdr_cache[2];

		/**
		 * Compact per-pass static part of an opaque command-bin entry.
		 *
		 * Purpose: Mirrors the resolved cache's pass-independent draw state
		 * (pipeline, vertex array, material uniform set, pass id, push-constant
		 * fields, owner flags) so opaque bin construction can copy a single
		 * 64-byte cache line instead of re-reading and re-validating the full
		 * GdrResolvedCache (which also carries the fallback-path key fields).
		 * Rebuilt together with the resolved cache whenever a cache miss stores
		 * or invalidates it.
		 * Parameters: N/A (plain data record).
		 * Returns: N/A.
		 * Side effects: None by itself; updated by _gdr_update_resolved_cache().
		 * Thread safety: Render-thread only; owned by the surface cache.
		 * Performance: Exactly one cache line per pass; the validation key folds
		 * every mutable cache key input into one 64-bit compare.
		 * Limitations: Only valid while flags has GDR_BIN_TEMPLATE_VALID set;
		 * validation_key must match the key computed for the current element.
		 */
		struct GdrOpaqueBinTemplate {
			uint64_t validation_key = 0; ///< Folded validation key for the stored resolved state.
			uint64_t pass_id = 0; ///< Cached pass identity copied into bin entries.
			RID pipeline_rd; ///< Resolved render pipeline.
			RID vertex_array_rd; ///< Resolved vertex array.
			RID material_uniform_set; ///< Material uniform set (may be invalid).
			uint32_t base_vertex = 0; ///< Base vertex offset for the command.
			uint32_t push_constant_size = 0; ///< Push-constant byte size.
			uint32_t uv_offset = 0; ///< Cached push-constant uv_offset.
			uint32_t owner_flags = 0; ///< Cached owner flags including feedback bit.
			uint32_t flags = 0; ///< Bitmask of GdrOpaqueBinTemplateFlags.
			uint32_t pad = 0; ///< Padding to keep the record at one cache line.
		};

		/** Bit flags describing a GdrOpaqueBinTemplate's state. */
		enum GdrOpaqueBinTemplateFlags {
			GDR_BIN_TEMPLATE_VALID = 1 << 0, ///< Template mirrors a valid resolved cache entry.
			GDR_BIN_TEMPLATE_USES_TIME = 1 << 1, ///< Cached shader uses TIME (redraw request).
		};

		mutable GdrOpaqueBinTemplate gdr_bin_template[2]; ///< Static opaque bin templates (0 color, 1 depth).
		uint32_t gdr_surface_id = UINT32_MAX; ///< Persistent GDR surface metadata id (or UINT32_MAX).
		bool gdr_surface_dirty = false; ///< True when the surface is queued for GPU metadata upload.
		uint32_t gdr_desc_owner_flags = 0; ///< Cached owner flags bits (0-16) for fast element validation.
		RID gdr_desc_xforms_uniform_set; ///< Cached owner transforms uniform set.
		bool gdr_desc_instance_empty = false; ///< Cached owner instance_count == 0.
		bool gdr_desc_instance_single = false; ///< Cached owner instance_count <= 1.
		bool gdr_desc_material_feedback_valid = false; ///< Cached material feedback RID validity.
		uint32_t gdr_desc_instance_id = UINT32_MAX; ///< Cached owner GDR id for descriptor building.
		uint32_t gdr_desc_flags = 0; ///< Cached instance flags for descriptor building.
		uint32_t gdr_desc_gi_offset = 0; ///< Cached GI offset for descriptor building.
		bool gdr_desc_cant_repeat = false; ///< Cached repeat eligibility flag.
		bool gdr_desc_mirror = false; ///< Cached instance mirror flag.
		uint64_t gdr_gpu_lod_safe_key = 0; ///< Cached policy key for gdr_gpu_lod_safe_value.
		bool gdr_gpu_lod_safe_value = false; ///< Cached _gdr_gpu_lod_element_safe() result.
		bool gdr_gpu_lod_safe_valid = false; ///< True when gdr_gpu_lod_safe_key/value are populated.

		// Last opaque-pass layout signature used by the GDR render-list cache
		// validity check. Kept separately from surf->sort/color_pass_inclusion_mask
		// because a directional shadow pass overwrites those shared fields on the
		// same surface before the opaque fill runs; comparing against them made
		// gdr_layout_generation bump every frame whenever a shadow pass was
		// present (opaque layout cache miss -> full descriptor rebuild each frame).
		uint32_t gdr_opaque_layout_uses_flags = 0; ///< uses_forward_gi/lightmap bits of the last opaque fill.
		uint32_t gdr_opaque_layout_color_mask = 0; ///< color_pass_inclusion_mask of the last opaque fill.
		uint64_t gdr_opaque_layout_key1_masked = 0; ///< sort_key1 of the last opaque fill (masked).
		uint64_t gdr_opaque_layout_key2 = 0; ///< sort_key2 of the last opaque fill.
		bool gdr_opaque_layout_valid = false; ///< True once an opaque fill recorded the signature.

		void *surface_shadow = nullptr;
		RID material_uniform_set_shadow;
		SceneShaderForwardClustered::ShaderData *shader_shadow = nullptr;

		GeometryInstanceSurfaceDataCache *next = nullptr;
		GeometryInstanceForwardClustered *owner = nullptr;
		SelfList<GeometryInstanceSurfaceDataCache> compilation_dirty_element;
		SelfList<GeometryInstanceSurfaceDataCache> compilation_all_element;

		GeometryInstanceSurfaceDataCache() :
				compilation_dirty_element(this), compilation_all_element(this) {}
	};

	/**
	 * Checks whether a surface's resolved GDR cache entry matches this call.
	 *
	 * Purpose: Avoids repeating pipeline/vertex/uniform resolution for
	 * instances that share a frame-stable vertex array.
	 * Parameters: p_cache - cached entry to test; p_pass_id - current pass
	 * identity; p_element_info - current element flags/LOD; p_owner_flags -
	 * owner flag key; p_mesh_cache_generation - surface cache generation;
	 * p_shader - current shader; p_material_uniform_set - current material
	 * set; p_xforms_uniform_set - current transforms set; p_map_version -
	 * pipeline map version.
	 * Returns: true when every field matches and the entry is valid.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; a short series of scalar compares.
	 * Limitations: Callers must have already checked cacheability.
	 */
	_FORCE_INLINE_ bool _gdr_resolved_cache_matches(const GeometryInstanceSurfaceDataCache::GdrResolvedCache &p_cache, uint64_t p_pass_id, const RenderElementInfo &p_element_info, uint32_t p_owner_flags, uint64_t p_mesh_cache_generation, const SceneShaderForwardClustered::ShaderData *p_shader, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, uint32_t p_map_version) const;

	/**
	 * Writes a resolved draw state into a surface's GDR cache entry.
	 *
	 * Purpose: Records the resolved pipeline/vertex/uniform state for reuse by
	 * other instances of the same surface within and across frames.
	 * Parameters: r_cache - entry to populate; p_pass_id, p_element_info,
	 * p_owner_flags, p_mesh_cache_generation, p_shader,
	 * p_material_uniform_set, p_xforms_uniform_set, p_map_version - key
	 * fields; p_vertex_array_rd, p_index_array_rd, p_pipeline_rd - resolved
	 * resources; p_push_constant - push constants with per-instance fields
	 * cleared (only uv_offset is retained; other fields are always zero for
	 * cached state); p_push_constant_size - byte size; p_base_vertex - base
	 * vertex; p_index_count - draw index count; p_uses_time - shader TIME
	 * flag.
	 * Returns: Nothing.
	 * Side effects: Overwrites r_cache and marks it valid.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; a handful of stores.
	 * Limitations: Must only be called for cacheable elements (shared vertex
	 * array, non-ubershader, single instance).
	 */
	_FORCE_INLINE_ void _gdr_store_resolved_cache(GeometryInstanceSurfaceDataCache::GdrResolvedCache &r_cache, uint64_t p_pass_id, const RenderElementInfo &p_element_info, uint32_t p_owner_flags, uint64_t p_mesh_cache_generation, const SceneShaderForwardClustered::ShaderData *p_shader, void *p_mesh_surface, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, uint32_t p_map_version, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_pipeline_rd, const SceneState::PushConstant &p_push_constant, uint32_t p_push_constant_size, uint32_t p_base_vertex, uint32_t p_index_count, bool p_uses_time) const;

	/**
	 * Binds the global scene, render-pass and default-transform uniform sets.
	 *
	 * Purpose: Shared render-list prologue for the direct and indirect paths so
	 * both bind identical global state at the start of every call.
	 * Parameters: p_draw_list - target draw list; p_params - render-list
	 * parameters supplying the render-pass uniform set.
	 * Returns: Nothing.
	 * Side effects: Records three uniform-set bind commands into p_draw_list.
	 * Thread safety: Render-thread only.
	 * Performance: Three RenderingDevice calls; called once per render-list
	 * call.
	 * Limitations: Must be called before any element bind/draw commands.
	 */
	_FORCE_INLINE_ void _bind_global_render_state(RenderingDevice::DrawListID p_draw_list, const RenderListParameters *p_params) const;

	/**
	 * Determines the polygon cull variant for an element.
	 *
	 * Purpose: Shared pass-mode/mirror/double-sided-shadow cull selection for
	 * direct and indirect pipeline-key construction.
	 * Parameters: p_surf - surface cache; p_params - render-list parameters
	 * (reverse_cull).
	 * Returns: CullVariant for the element.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; compile-time pass-mode branches plus one mirror
	 * check.
	 * Limitations: Requires p_surf and its owner to be valid.
	 */
	template <PassMode p_pass_mode>
	_FORCE_INLINE_ SceneShaderForwardClustered::ShaderData::CullVariant _resolve_element_cull_variant(const GeometryInstanceSurfaceDataCache *p_surf, const RenderListParameters *p_params) const;

	/**
	 * Builds the shader specialization for an element.
	 *
	 * Purpose: Shared specialization setup (multimesh flags, material feedback,
	 * color-pass light flags) for direct and indirect paths.
	 * Parameters: p_surf - surface cache; p_params - render-list parameters;
	 * p_element_info - per-element light/LOD flags; r_specialization - output
	 * specialization.
	 * Returns: Nothing.
	 * Side effects: Overwrites r_specialization.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; scalar copies and flag tests.
	 * Limitations: Forward-GI/lightmap selection for color passes is completed
	 * by _build_element_pipeline_key().
	 */
	template <PassMode p_pass_mode>
	_FORCE_INLINE_ void _build_element_specialization(const GeometryInstanceSurfaceDataCache *p_surf, const RenderListParameters *p_params, const RenderElementInfo &p_element_info, SceneShaderForwardClustered::ShaderSpecialization &r_specialization) const;

	/**
	 * Resolves the pipeline version enum for a pass mode.
	 *
	 * Purpose: Keeps the pass-mode-to-version switch in one small helper used
	 * by direct and indirect pipeline-key construction.
	 * Parameters: p_params - render-list parameters (view_count).
	 * Returns: PipelineVersion for the pass.
	 * Side effects: May raise ERR_FAIL for invalid multiview combinations.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; compile-time pass-mode switch.
	 * Limitations: Invalid view/pass combinations report errors as before.
	 */
	template <PassMode p_pass_mode>
	_FORCE_INLINE_ SceneShaderForwardClustered::PipelineVersion _resolve_pipeline_version(const RenderListParameters *p_params) const;

	/**
	 * Issues the initial two element-array prefetches before a render loop.
	 *
	 * Purpose: Hides cache-miss latency of the first sorted elements; shared by
	 * direct and indirect paths.
	 * Parameters: p_params - render-list parameters; p_from_element /
	 * p_to_element - element range.
	 * Returns: Nothing.
	 * Side effects: CPU cache prefetch hints only; no semantic effect.
	 * Thread safety: Render-thread only.
	 * Performance: At most two prefetch instructions.
	 * Limitations: None; out-of-range indices are guarded.
	 */
	_FORCE_INLINE_ void _prefetch_render_list_start(const RenderListParameters *p_params, uint32_t p_from_element, uint32_t p_to_element) const;

	/**
	 * Resolves the direct-path pipeline for an element.
	 *
	 * Purpose: Runs the original per-element ubershader fallback loop with the
	 * per-surface pipeline cache and prev-shader/hash shortcut, keeping the
	 * direct path independent of GDR cache state.
	 * Parameters: p_surf - surface cache; p_shader - resolved shader;
	 * p_pipeline_key - pipeline key (ubershader advanced by fallback);
	 * p_specialization - shader specialization; p_cull_mode - polygon cull
	 * mode; p_emulate_point_size - point-size emulation flag; p_mesh_surface -
	 * opaque surface; p_prev_shader / p_prev_pipeline_hash - previous-pipeline
	 * shortcut state updated on resolution; r_pipeline_rd - resolved pipeline;
	 * r_vertex_array_rd - resolved vertex array; r_base_vertex - output base
	 * vertex; r_shared_vertex_array - output shared-array flag.
	 * Returns: true when a valid pipeline was resolved.
	 * Side effects: May update the per-surface pipeline cache and previous
	 * shader/hash state; may allocate GPU pipelines/vertex arrays.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; two-entry per-surface cache and prev-shader
	 * shortcut avoid hash-map lookups.
	 * Limitations: Does not finalize push constants or resolve the index
	 * array; callers do that after this returns true.
	 */
	bool _resolve_pipeline_direct(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, SceneShaderForwardClustered::ShaderData::PipelineKey &p_pipeline_key, const SceneShaderForwardClustered::ShaderSpecialization &p_specialization, RD::PolygonCullMode p_cull_mode, bool p_emulate_point_size, void *p_mesh_surface, SceneShaderForwardClustered::ShaderData *&p_prev_shader, uint32_t &p_prev_pipeline_hash, RID &r_pipeline_rd, RID &r_vertex_array_rd, uint32_t &r_base_vertex, bool &r_shared_vertex_array);

	/**
	 * Binds geometry, pipeline and uniform state for a direct draw.
	 *
	 * Purpose: Deduplicates vertex/index/material/xforms binds in the direct
	 * path while keeping its original bind semantics (pipeline bound when
	 * non-null).
	 * Parameters: p_draw_list - target draw list; p_pipeline_rd - pipeline
	 * RID; p_vertex_array_rd / p_index_array_rd - geometry arrays;
	 * p_material_uniform_set / p_xforms_uniform_set - uniform sets;
	 * p_prev_vertex_array_rd, p_prev_index_array_rd,
	 * p_prev_material_uniform_set, p_prev_xforms_uniform_set - last bound
	 * state updated in place.
	 * Returns: Nothing.
	 * Side effects: Records bind commands and updates previous-state trackers.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); skips redundant binds.
	 * Limitations: Material and transforms uniform set validity is checked
	 * before binding.
	 */
	void _bind_direct_draw_state(RenderingDevice::DrawListID p_draw_list, const RID &p_pipeline_rd, const RID &p_vertex_array_rd, const RID &p_index_array_rd, const RID &p_material_uniform_set, const RID &p_xforms_uniform_set, RID &p_prev_vertex_array_rd, RID &p_prev_index_array_rd, RID &p_prev_material_uniform_set, RID &p_prev_xforms_uniform_set);

	/**
	 * Records one direct draw command with its push constants.
	 *
	 * Purpose: Handles point-size emulation, multimesh indirect and indexed/
	 * non-indexed base-vertex draws exactly as the original direct path.
	 * Parameters: p_draw_list - target draw list; p_surf - surface cache;
	 * p_mesh_surface - opaque surface; p_element_info - element repeat count;
	 * p_index_array_rd - bound index array; p_base_vertex - base vertex;
	 * p_emulate_point_size - point-size emulation flag; p_push_constant /
	 * p_push_constant_size - push constants to upload.
	 * Returns: Nothing.
	 * Side effects: Records a push-constant update and draw command; may emit
	 * a warning for indirect draws with emulated point size.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); one draw call.
	 * Limitations: Must be called after pipeline/geometry/uniform binds.
	 */
	void _submit_direct_draw(RenderingDevice::DrawListID p_draw_list, const GeometryInstanceSurfaceDataCache *p_surf, void *p_mesh_surface, const RenderElementInfo &p_element_info, const RID &p_index_array_rd, uint32_t p_base_vertex, bool p_emulate_point_size, const SceneState::PushConstant &p_push_constant, size_t p_push_constant_size);

	/**
	 * Tries the fast resolved-cache path for one element.
	 *
	 * Purpose: On a stable resolved-cache hit, validates the cached surface
	 * state and appends the indirect command directly, avoiding the full
	 * GdrElementState initialization, material/shader resolution and cache
	 * copy performed by the generic path.
	 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
	 * p_params - render-list parameters; p_pass_id - current pass identity;
	 * p_element_index - element index in the render list; p_element_offset -
	 * render-list element offset; p_shadow_pass - true for shadow passes;
	 * r_uses_time - output true when the cached shader uses TIME.
	 * Returns: true when the fast path appended the draw; false to run the
	 * generic element-resolution path.
	 * Side effects: Calls material->set_as_used() on a hit and appends to the
	 * current indirect command/draw-item scratch vectors.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; a short series of cached comparisons on hit.
	 * Limitations: Only handles cacheable, shared-vertex-array, non-ubershader
	 * elements with normal debug draw mode.
	 */
	template <PassMode p_pass_mode>
	_FORCE_INLINE_ bool _gdr_try_fast_cached_element(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_element_index, uint32_t p_element_offset, bool p_shadow_pass, bool &r_uses_time);

	/**
	 * Tries the GDR indirect pipeline caches for a resolved key hash.
	 *
	 * Purpose: Separates cache probing (shared thread-local cache plus
	 * per-surface two-entry cache) from the ubershader fallback loop.
	 * Parameters: p_surf - surface cache; p_shader - shader data;
	 * p_pipeline_hash - key hash; p_map_version - pipeline map version;
	 * r_pipeline_rd - output pipeline.
	 * Returns: true on a cache hit; false on a miss.
	 * Side effects: Promotes a shared-cache hit into the per-surface cache and
	 * may swap the two per-surface entries.
	 * Thread safety: Render-thread only; shared cache is thread_local.
	 * Performance: O(1); two-to-three entry comparisons.
	 * Limitations: Does not create pipelines; callers handle misses.
	 */
	bool _gdr_try_pipeline_cache_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, uint32_t p_pipeline_hash, uint32_t p_map_version, RID &r_pipeline_rd);

	/**
	 * Stores a newly created pipeline in the GDR indirect caches.
	 *
	 * Purpose: Updates both the per-surface two-entry cache and the shared
	 * thread-local cache after a pipeline hash-map lookup succeeds.
	 * Parameters: p_surf - surface cache; p_shader - shader data;
	 * p_pipeline_hash - key hash; p_map_version - map version; p_pipeline_rd -
	 * resolved pipeline.
	 * Returns: Nothing.
	 * Side effects: Overwrites cache entries.
	 * Thread safety: Render-thread only; shared cache is thread_local.
	 * Performance: O(1); a few stores.
	 * Limitations: Call only with a valid pipeline.
	 */
	void _gdr_store_pipeline_cache_indirect(const GeometryInstanceSurfaceDataCache *p_surf, SceneShaderForwardClustered::ShaderData *p_shader, uint32_t p_pipeline_hash, uint32_t p_map_version, const RID &p_pipeline_rd);

	/**
	 * Resolves all draw state for one element on the GDR indirect path.
	 *
	 * Purpose: Splits the indirect loop body into a focused per-element setup
	 * step: material/shader selection, cacheability check, resolved-cache hit
	 * or uncached pipeline resolution.
	 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
	 * p_params - render-list parameters; p_pass_id - current pass identity;
	 * p_element_index - element index in the render list; p_shadow_pass - true
	 * for shadow passes; p_framebuffer_format - framebuffer format; r_state -
	 * output state (pipeline_valid indicates success).
	 * Returns: Nothing.
	 * Side effects: May query storage singletons, resolve pipelines/vertex
	 * arrays and update per-surface/shared pipeline caches.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; resolved-cache hits skip pipeline key
	 * construction and resolution.
	 * Limitations: Caller must have already filtered inclusion masks and
	 * zero-instance owners.
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	void _gdr_prepare_element_state(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, uint64_t p_pass_id, uint32_t p_element_index, bool p_shadow_pass, RenderingDevice::FramebufferFormatID p_framebuffer_format, GdrElementState &r_state);

	/**
	 * Fills the element state from a matching resolved-cache entry.
	 *
	 * Purpose: Fast path for cache hits; copies cached pipeline/vertex/uniform
	 * state and restores the per-element base_index.
	 * Parameters: p_cache - matching cache entry; p_base_index - current
	 * element base_index; r_state - state to populate.
	 * Returns: Nothing.
	 * Side effects: Overwrites the output state fields.
	 * Thread safety: Render-thread only.
	 * Performance: Inline; a few copies.
	 * Limitations: Call only after _gdr_resolved_cache_matches() returned true.
	 */
	void _gdr_load_cached_element_state(const GeometryInstanceSurfaceDataCache::GdrResolvedCache &p_cache, uint32_t p_base_index, GdrElementState &r_state) const;

	/**
	 * Resolves draw state for an element that missed the resolved cache.
	 *
	 * Purpose: Builds the pipeline key, resolves the pipeline via the shared
	 * cache/ubershader fallback, finalizes push constants and resolves index
	 * array and motion-vector offsets.
	 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
	 * p_params - render-list parameters; p_framebuffer_format - framebuffer
	 * format; r_state - input material/shader/emulation state, populated with
	 * resolved pipeline/vertex/uniform/index data on success.
	 * Returns: Nothing; r_state.pipeline_valid indicates success.
	 * Side effects: May allocate GPU pipelines/vertex arrays and update caches.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path on cache miss; ubershader fallback loop.
	 * Limitations: Requires r_state material/shader/mesh_surface/emulate flags
	 * already filled by _gdr_prepare_element_state().
	 */
	template <PassMode p_pass_mode, uint32_t p_color_pass_flags>
	void _gdr_resolve_uncached_element_state(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const RenderListParameters *p_params, RenderingDevice::FramebufferFormatID p_framebuffer_format, GdrElementState &r_state);

	/**
	 * Queues one resolved element as an indirect run or fallback draw item.
	 *
	 * Purpose: Chooses between merged multi-draw indirect submission and exact
	 * fallback draws, and updates the resolved-state cache after a miss.
	 * Parameters: p_surf - surface cache; p_element_info - element flags/LOD;
	 * p_state - resolved element state; p_element_index - element index;
	 * p_element_offset - render-list element offset; p_pass_id - current pass
	 * identity.
	 * Returns: Nothing.
	 * Side effects: Appends to gdr_indirect_commands/gdr_draw_items and may
	 * update the surface's GDR cache entry.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); merges with the previous item when state matches.
	 * Limitations: Call only when p_state.pipeline_valid is true.
	 */
	template <PassMode p_pass_mode>
	void _gdr_queue_element_draw(const GeometryInstanceSurfaceDataCache *p_surf, const RenderElementInfo &p_element_info, const GdrElementState &p_state, uint32_t p_element_index, uint32_t p_element_offset, uint64_t p_pass_id);

	/**
	 * Updates the surface's GDR resolved cache from a resolved element state.
	 *
	 * Purpose: Stores reusable state for cacheable elements (mirroring the
	 * compact opaque bin template) or invalidates a previously valid entry
	 * when the element is no longer cacheable.
	 * Parameters: p_surface - surface cache owning the resolved cache and bin
	 * template; p_pass_index - 0 color, 1 depth/other passes; p_element_info -
	 * element flags/LOD; p_state - resolved element state; p_pass_id - current
	 * pass identity; p_index_count - draw index count.
	 * Returns: Nothing.
	 * Side effects: Writes or invalidates gdr_cache and gdr_bin_template for
	 * the pass slot.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); a few stores.
	 * Limitations: Must be called only after a cache miss (p_state.resolved_hit
	 * false) so hits are not rewritten needlessly.
	 */
	void _gdr_update_resolved_cache(const GeometryInstanceSurfaceDataCache *p_surface, int p_pass_index, const RenderElementInfo &p_element_info, const GdrElementState &p_state, uint64_t p_pass_id, uint32_t p_index_count) const;

	/**
	 * Uploads queued indirect commands to the reusable slot buffer.
	 *
	 * Purpose: Separates the single command-buffer upload from draw replay.
	 * Parameters: p_buffer_slot - reusable buffer slot; r_indirect_buffer -
	 * output valid buffer RID (invalid when there are no commands).
	 * Returns: Nothing.
	 * Side effects: May grow/recreate the slot buffer and uploads
	 * gdr_indirect_commands.
	 * Thread safety: Render-thread only.
	 * Performance: One buffer_update per render-list call with commands.
	 * Limitations: No-op upload when gdr_indirect_commands is empty.
	 */
	void _gdr_upload_indirect_commands(uint32_t p_buffer_slot, RID &r_indirect_buffer);

	/**
	 * Replays one queued GDR draw item.
	 *
	 * Purpose: Splits per-item draw submission (merged multi-draw indirect,
	 * single indirect or fallback) from the replay loop.
	 * Parameters: p_draw_list - target draw list; p_item - queued item;
	 * p_indirect_buffer - uploaded indirect command buffer (valid when the
	 * item is an indirect run).
	 * Returns: Nothing.
	 * Side effects: Records push-constant and draw commands into p_draw_list.
	 * Thread safety: Render-thread only.
	 * Performance: O(1); one draw call or indirect run.
	 * Limitations: Bind state must already be set by
	 * _gdr_bind_draw_item_state().
	 */
	void _gdr_submit_draw_item(RenderingDevice::DrawListID p_draw_list, const GdrDrawItem &p_item, const RID &p_indirect_buffer, bool p_force_indirect);

	class GeometryInstanceForwardClustered : public RenderGeometryInstanceBase {
	public:
		// lightmap
		RID lightmap_instance;
		Rect2 lightmap_uv_scale;
		uint32_t lightmap_slice_index;
		GeometryInstanceLightmapSH *lightmap_sh = nullptr;

		//used during rendering

		uint32_t gi_offset_cache = 0;
		bool store_transform_cache = true;
		RID transforms_uniform_set;
		uint64_t skeleton_uniform_set_generation = 0; ///< Skeleton atlas buffer generation bound in transforms_uniform_set.
		uint32_t instance_count = 0;
		uint32_t trail_steps = 1;
		bool can_sdfgi = false;
		bool using_projectors = false;
		bool using_softshadows = false;

		//used during setup
		uint64_t prev_transform_change_frame = 0xFFFFFFFF;
		enum TransformStatus {
			NONE,
			MOVED,
			TELEPORTED,
		} transform_status = TransformStatus::MOVED;
		Transform3D prev_transform;
		RID voxel_gi_instances[MAX_VOXEL_GI_INSTANCESS_PER_INSTANCE];
		GeometryInstanceSurfaceDataCache *surface_caches = nullptr;
		RID gdr_skeleton_rid; ///< Cached copy of data->skeleton to avoid per-frame heap pointer chase in render-list fill.
		// Static GPU BoneAttachment prop source (M2). When enabled, the GPU
		// derives this instance's transform/AABB from the skeleton global-pose
		// mirror instead of relying on per-frame CPU transform updates.
		RID gdr_attachment_skeleton; ///< Renderer skeleton RID supplying the attachment bone.
		int32_t gdr_attachment_bone = -1; ///< Skeleton bone index driving the prop.
		Transform3D gdr_attachment_skeleton_world; ///< Skeleton3D global transform at registration/refresh.
		Transform3D gdr_attachment_mesh_local; ///< Prop MeshInstance3D local transform relative to BoneAttachment3D.
		bool gdr_attachment_enabled = false; ///< True when GPU attachment transform/AABB path is active.
		SelfList<GeometryInstanceForwardClustered> dirty_list_element;
		uint32_t gdr_instance_id = UINT32_MAX; ///< Persistent GDR instance metadata id (or UINT32_MAX).
		bool gdr_instance_dirty = false; ///< True when the instance is queued for GPU metadata upload.
		bool gdr_bounds_dirty = false; ///< True when the local AABB changed while GPU spatial bounds tracking is active.
		SelfList<GeometryInstanceForwardClustered> gdr_pending_transform_element; ///< Queued for cached-layout transform rollover checks.
		SelfList<GeometryInstanceForwardClustered> gdr_bounds_dirty_element; ///< Queued for cached-layout spatial dirty-bounds upload.
		uint64_t gdr_render_list_cache_epoch = 0; ///< Epoch of the cached render-list layout containing this instance.
		// GPU-computed world-space skinned AABB mirrored back to the CPU (one
		// frame behind) for shadow/secondary caster culling while GPU animation
		// owns the skeleton. Valid only while gdr_shadow_world_valid is set.
		float gdr_shadow_world_min[3] = { 0.0f, 0.0f, 0.0f }; ///< Mirrored world AABB minimum.
		float gdr_shadow_world_max[3] = { 0.0f, 0.0f, 0.0f }; ///< Mirrored world AABB maximum.
		bool gdr_shadow_world_valid = false; ///< True when the mirrored bounds are present.
		// Cached GPU AABB mapping (atlas offset + surface profile range) so
		// per-frame transform churn does not repeat the mesh/skeleton lookups.
		uint32_t gdr_cached_aabb_atlas_offset = 0; ///< Cached atlas vec4 offset.
		uint32_t gdr_cached_aabb_surface_offset = 0; ///< Cached first surface profile index.
		uint32_t gdr_cached_aabb_surface_count = 0; ///< Cached surface profile count.
		uint32_t gdr_cached_aabb_flags = 0; ///< Cached AABB info flags.
		float gdr_cached_aabb_extra_margin = 0.0f; ///< Cached extra margin.
		uint64_t gdr_cached_aabb_key = 0; ///< Hash of the inputs the cache was built from.
		bool gdr_cached_aabb_valid = false; ///< True when the cached AABB mapping is usable.

		/**
		 * Constructs an instance with its intrusive list elements bound.
		 *
		 * Purpose: Initializes each SelfList element with its owner pointer so
		 * dirty, rollover and bounds queues can link the instance without
		 * allocation.
		 * Parameters: None.
		 * Returns: N/A.
		 * Side effects: Links SelfList owner pointers to this instance.
		 * Thread safety: Render-thread allocation only.
		 * Performance: Three pointer stores.
		 * Limitations: Instance must outlive any list membership; destructor
		 * SelfList elements unlink automatically.
		 */
		GeometryInstanceForwardClustered() :
				dirty_list_element(this),
				gdr_pending_transform_element(this),
				gdr_bounds_dirty_element(this) {}

		virtual void _mark_dirty() override;

		virtual void set_skeleton(RID p_skeleton) override;
		virtual void set_gdr_attachment(RID p_skeleton, int32_t p_bone, const Transform3D &p_skeleton_world, const Transform3D &p_mesh_local, bool p_enabled) override;
		virtual void set_mesh_instance(RID p_mesh_instance) override;
		virtual void set_transform(const Transform3D &p_transform, const AABB &p_aabb, const AABB &p_transformed_aabb) override;
		virtual void set_aabb(const AABB &p_aabb, const AABB &p_transformed_aabb) override;
		virtual void set_lod_bias(float p_lod_bias) override;
		virtual void set_layer_mask(uint32_t p_layer_mask) override;
		virtual void set_fade_range(bool p_enable_near, float p_near_begin, float p_near_end, bool p_enable_far, float p_far_begin, float p_far_end) override;
		virtual void set_parent_fade_alpha(float p_alpha) override;
		virtual void set_transparency(float p_transparency) override;
		virtual void set_instance_shader_uniforms_offset(int32_t p_offset) override;
		virtual void reset_motion_vectors() override;
		virtual void set_use_lightmap(RID p_lightmap_instance, const Rect2 &p_lightmap_uv_scale, int p_lightmap_slice_index) override;
		virtual void set_lightmap_capture(const Color *p_sh9) override;
		virtual void set_ignore_all_culling(bool p_enabled) override;

		virtual void clear_light_instances() override {}
		virtual void pair_light_instance(const RID p_light_instance, RSE::LightType light_type, uint32_t placement_idx) override {}
		virtual void pair_reflection_probe_instances(const RID *p_reflection_probe_instances, uint32_t p_reflection_probe_instance_count) override {}
		virtual void pair_decal_instances(const RID *p_decal_instances, uint32_t p_decal_instance_count) override {}
		virtual void pair_voxel_gi_instances(const RID *p_voxel_gi_instances, uint32_t p_voxel_gi_instance_count) override;

		virtual void set_softshadow_projector_pairing(bool p_softshadow, bool p_projector) override;
	};

	// GDR GPU instance preparation (gpu_instance_prep). CPU keeps persistent
	// per-instance and per-surface metadata mirrors; dirty entries are uploaded
	// as compact lists and scattered by compute before the per-element pass
	// expands them into SceneState::InstanceData.

	/**
	 * Persistent per-instance metadata mirrored on the GPU (196 bytes).
	 *
	 * When gpu_spatial_processing is active, aabb_min/aabb_max hold the
	 * instance's local-space AABB and world_aabb_min/max hold the GPU-computed
	 * world-space AABB used by culling. When the stage is inactive,
	 * aabb_min/aabb_max hold the CPU-computed world AABB as before and the
	 * world_* fields are unused.
	 */
	struct GdrInstanceMeta {
		float transform[12]; ///< Transposed 3x4 model transform.
		float prev_transform[12]; ///< Transposed 3x4 previous transform.
		uint32_t layer_mask; ///< Instance layer mask.
		uint32_t instance_uniforms_ofs; ///< Instance shader uniforms base offset.
		float lightmap_uv_scale[4]; ///< Lightmap UV rect (position.xy, size.xy).
		uint32_t store_transform_cache; ///< 1 when transform is stored, 0 for identity.
		float aabb_min[4]; ///< Local AABB minimum (spatial on) or world AABB minimum (spatial off).
		float aabb_max[4]; ///< Local AABB maximum (spatial on) or world AABB maximum (spatial off).
		float world_aabb_min[4]; ///< GPU-computed world-space AABB minimum (spatial stage only).
		float world_aabb_max[4]; ///< GPU-computed world-space AABB maximum (spatial stage only).
		uint32_t cull_flags; ///< Bit 0: ignore all culling.
		float lod_model_scale; ///< Cached lod_model_scale * lod_bias product for GPU LOD selection.
	};

	/** Persistent per-surface metadata mirrored on the GPU (48 bytes). */
	struct GdrSurfaceMeta {
		float compressed_aabb_position[4]; ///< Compressed AABB position (w unused).
		float compressed_aabb_size[3]; ///< Compressed AABB size.
		uint32_t material_feedback_index; ///< Texture-streaming feedback index or UINT32_MAX.
		float uv_scale[4]; ///< Compressed UV scale.
	};

	/**
	 * Static GPU LOD selection profile for one surface metadata slot.
	 *
	 * Purpose: Lets the culling compute shader select the same LOD level as
	 * mesh_surface_get_lod() and rewrite the indirect command's index range
	 * into the combined index buffer, so animated LOD changes do not
	 * invalidate the persistent command stream.
	 * Parameters: N/A (plain data record indexed by surface metadata id).
	 * Returns: N/A.
	 * Side effects: Uploaded with dirty surface metadata; read by cull.glsl.
	 * Thread safety: Render-thread only.
	 * Performance: Fixed 208-byte record; written once per surface creation.
	 * Limitations: Level count must not exceed GDR::LOD_PROFILE_MAX_LEVELS.
	 */
	struct GdrLodProfile {
		uint32_t level_count = 0; ///< Number of levels (base + generated LODs).
		uint32_t pad[3] = {}; ///< Padding to 16-byte header.
		float edge_length[GDR::LOD_PROFILE_MAX_LEVELS] = {}; ///< Per-level edge length (level 0 unused).
		uint32_t index_count[GDR::LOD_PROFILE_MAX_LEVELS] = {}; ///< Per-level index count.
		uint32_t first_index[GDR::LOD_PROFILE_MAX_LEVELS] = {}; ///< Per-level first index in the combined index buffer.
	};

	/** Per-element descriptor expanded into SceneState::InstanceData (16 bytes). */
	struct GdrElementDesc {
		uint32_t instance_id; ///< Index into the persistent instance metadata buffer.
		uint32_t surface_id; ///< Index into the persistent surface metadata buffer.
		uint32_t flags; ///< Instance render flags.
		uint32_t gi_offset; ///< GI/lightmap offset.
	};

	/** Per-GDR-instance static data for GPU skinned AABB derivation (32 bytes). */
	struct GdrAabbInstanceInfo {
		uint32_t atlas_offset; ///< Skeleton atlas vec4 offset.
		uint32_t surface_offset; ///< First surface profile index.
		uint32_t surface_count; ///< Number of surface profiles for this instance.
		uint32_t flags; ///< Bit 0: GPU AABB computation enabled.
		float extra_margin; ///< Extra visibility margin matching CPU AABB growth.
		float pad[3]; ///< Padding to 32 bytes.
	};

	/**
	 * Per-GDR-instance static attachment transform mapping (128 bytes).
	 *
	 * Purpose: Lets the GPU animation/AABB pass derive a visual-only
	 * BoneAttachment prop's transform from the GPU global-pose mirror and
	 * update its instance metadata/AABB without CPU transform notifications.
	 * Parameters: N/A (plain data record indexed by GDR instance id).
	 * Side effects: Uploaded in GdrDirtyInstance entries and read by
	 * gdr_anim_aabb.glsl.
	 * Thread safety: Render-thread only.
	 * Performance: One persistent record per instance; uploaded only on dirty
	 * metadata (or atlas layout) changes.
	 * Limitations: flags bit 0 must be clear unless the instance has a valid
	 * skeleton atlas slot and bone index.
	 */
	struct GdrAttachmentInfo {
		uint32_t flags = 0; ///< Bit 0: GPU attachment transform/AABB active.
		int32_t bone_index = -1; ///< Skeleton bone driving the attachment.
		uint32_t atlas_offset = 0; ///< Skeleton atlas/global-pose vec4 offset.
		uint32_t pad0 = 0; ///< Padding.
		float skeleton_world[12] = {}; ///< Skeleton3D global transform (row-major 3x4).
		float mesh_local[12] = {}; ///< Prop MeshInstance3D local transform relative to BoneAttachment3D (row-major 3x4).
		float lod_bias = 1.0f; ///< Instance LOD bias multiplied with GPU-derived model scale.
		float pad[3] = {}; ///< Padding to 128 bytes.
	};

	/** One dirty instance metadata entry uploaded to the compute scatter pass (360 bytes). */
	struct GdrDirtyInstance {
		uint32_t id; ///< Target metadata slot.
		GdrInstanceMeta meta; ///< New metadata contents.
		GdrAabbInstanceInfo aabb; ///< Static skinned-AABB profile mapping for GPU animation bounds.
		GdrAttachmentInfo attachment; ///< Static BoneAttachment prop transform mapping.
	};

	/** Per-mesh-surface static GPU AABB profile (96 bytes). */
	struct GdrAabbSurfaceProfile {
		uint32_t bone_offset; ///< First bone entry index.
		uint32_t bone_count; ///< Number of bone entries.
		uint32_t mode; ///< 0 = bone entries, 1 = static surface AABB.
		uint32_t pad0; ///< Padding.
		float skeleton_to_mesh[12]; ///< Post-union skeleton->mesh transform (row-major 3x4).
		float static_min[3]; ///< Static AABB minimum for mode 1.
		float pad1; ///< Padding.
		float static_max[3]; ///< Static AABB maximum for mode 1.
		float pad2; ///< Padding.
	};

	/** Per-active-bone AABB entry in skeleton space (32 bytes). */
	struct GdrAabbBoneEntry {
		int32_t bone_index; ///< Bone index in the skeleton.
		float aabb_min[3]; ///< Bone AABB minimum.
		float aabb_max[3]; ///< Bone AABB maximum.
		uint32_t pad; ///< Padding to 32 bytes.
	};

	/** Push constants for the GPU animation AABB compute shader (16 bytes). */
	struct GdrAnimAabbParams {
		uint32_t count; ///< Number of GDR instances to process.
		uint32_t pad[3]; ///< Padding to 16 bytes.
	};

	/** One dirty surface metadata entry uploaded to the compute scatter pass (260 bytes). */
	struct GdrDirtySurface {
		uint32_t id; ///< Target metadata slot.
		GdrSurfaceMeta meta; ///< New surface metadata contents.
		GdrLodProfile lod; ///< New GPU LOD profile for the same surface slot.
	};

	/**
	 * One dirty local-AABB entry for the GPU spatial stage (32 bytes).
	 *
	 * Purpose: Carries local-space bounds for skinned/instance AABB changes
	 * without re-uploading the full instance metadata; the spatial compute pass
	 * stores them and recomputes the world-space AABB on the GPU.
	 */
	struct GdrDirtyBounds {
		uint32_t id; ///< Target metadata slot.
		float aabb_min[3]; ///< Local AABB minimum.
		float aabb_max[3]; ///< Local AABB maximum.
		uint32_t pad; ///< Padding to 32 bytes.
	};

	/** Push constants for the instance-prep compute shader (16 bytes). */
	struct GdrPrepParams {
		uint32_t mode; ///< 0 = scatter instances, 1 = scatter surfaces, 2 = build InstanceData, 3 = scatter dirty bounds, 4 = compute world AABBs.
		uint32_t count; ///< Number of invocations.
		uint32_t base_index; ///< Output/descriptor base index for mode 2.
		uint32_t pad; ///< Padding to 16 bytes.
	};

	/** Push constants for the GPU culling/LOD compute shader (128 bytes). */
	struct GdrCullParams {
		float planes[24]; ///< Six camera planes as (nx, ny, nz, d).
		float camera_pos[4]; ///< Main camera origin (xyz) and pad for GPU LOD distance.
		uint32_t command_count; ///< Number of commands to process.
		uint32_t flags; ///< Bit 0: spatial world AABBs active; bit 1: GPU LOD selection active.
		float lod_distance_multiplier; ///< LOD distance multiplier matching _fill_render_list.
		float screen_mesh_lod_threshold; ///< Screen-space mesh LOD threshold in pixels.
	};

	/** Cached GDR render-list command stream for a render list/pass. */
	struct GdrRenderListCacheEntry {
		LocalVector<GdrDrawItem> draw_items; ///< Cached bind/draw items.
		LocalVector<GdrIndirectCommand> indirect_commands; ///< Cached CPU commands (fallback).
		LocalVector<GdrCullCommandTemplate> templates; ///< Cached cull templates.
		RID template_buffer; ///< Persistent GPU template buffer.
		uint32_t template_capacity = 0; ///< Template buffer capacity in entries.
		uint64_t template_generation = 0; ///< Bumped when template_buffer changes/updates.
		bool templates_uploaded = false; ///< True when templates match the GPU buffer.
		uint64_t signature = 0; ///< Render-list layout signature.
		uint64_t pass_id = 0; ///< GDR pass identity.
		uint64_t state_generation = 0; ///< Global structural state generation.
		uint32_t element_offset = 0; ///< Render-list element offset.
		uint32_t from_element = 0; ///< First element index of the call.
		uint32_t to_element = 0; ///< One-past-last element index of the call.
		uint32_t element_count = 0; ///< Render-list element count.
		bool valid = false; ///< True when this slot holds a valid cache entry.
		bool requests_redraw = false; ///< Cached TIME-shader redraw request.
		bool has_indirect = false; ///< True when templates/commands are non-empty.
	};

	/** Cached compute uniform set for GPU culling. */
	struct GdrCullUniformEntry {
		RID uniform_set; ///< Cached uniform set.
		RID output_buffer; ///< Output command buffer bound at creation.
		RID template_buffer; ///< Template buffer bound at creation.
		uint64_t template_generation = 0; ///< Template buffer generation.
		uint64_t prep_generation = 0; ///< GDR prep buffer generation.
		uint32_t render_list = 0; ///< Render-list slot selecting the descriptor buffer.
	};

	static_assert(sizeof(GdrInstanceMeta) == 196);
	static_assert(sizeof(GdrSurfaceMeta) == 48);
	static_assert(sizeof(GdrLodProfile) == 208);
	static_assert(sizeof(GdrElementDesc) == 16);
	static_assert(sizeof(GdrDirtyInstance) == 360);
	static_assert(sizeof(GdrAabbInstanceInfo) == 32);
	static_assert(sizeof(GdrAttachmentInfo) == 128);
	static_assert(sizeof(GdrAabbSurfaceProfile) == 96);
	static_assert(sizeof(GdrAabbBoneEntry) == 32);
	static_assert(sizeof(GdrDirtySurface) == 260);
	static_assert(sizeof(GdrDirtyBounds) == 32);
	static_assert(sizeof(GdrCullCommandTemplate) == 32);
	static_assert(sizeof(GdrCullParams) == 128);

	InstancePrepShaderRD gdr_prep_shader;
	RID gdr_prep_shader_version;
	RID gdr_prep_pipeline;
	RID gdr_instance_meta_buffer;
	RID gdr_surface_meta_buffer;
	RID gdr_lod_profile_buffer;
	RID gdr_instance_aabb_buffer; ///< Per-instance GPU AABB profile mapping (GdrAabbInstanceInfo).
	RID gdr_instance_attachment_buffer; ///< Per-instance GPU BoneAttachment prop mapping (GdrAttachmentInfo).
	RID gdr_aabb_surface_profile_buffer; ///< Surface AABB profile table for GPU animation bounds.
	RID gdr_aabb_bone_entry_buffer; ///< Bone AABB entry table for GPU animation bounds.
	RID gdr_anim_aabb_shadow_buffer; ///< GPU->CPU world skinned-AABB mirror for shadow caster culling.
	uint32_t gdr_anim_aabb_shadow_capacity = 0; ///< Instance capacity of the shadow AABB mirror.

	/**
	 * Async read-back sink for the GPU skinned-AABB shadow-bounds mirror.
	 *
	 * Purpose: `buffer_get_data_async` requires an Object-bound Callable, but
	 * RenderForwardClustered does not derive from Object. This tiny helper owns
	 * that Callable; when the deferred GPU->CPU copy of the shadow-bounds buffer
	 * completes it forwards the bytes back to the owning renderer for application.
	 * Parameters: N/A (member type).
	 * Returns: N/A.
	 * Side effects: Calls RenderForwardClustered::_gdr_apply_shadow_bounds.
	 * Thread safety: The callback runs on the render thread during the RD
	 * frame-end fence wait (RenderingDevice::_stall_for_frame), sequentially with
	 * render-list fill, so no locking is required.
	 * Performance: One small object; the per-callback path is allocation-free.
	 * Limitations: Internal, not registered with ClassDB; created/freed with the
	 * owning renderer.
	 */
	class GdrShadowBoundsReadback : public Object {
		RenderForwardClustered *owner = nullptr;

	public:
		void set_owner(RenderForwardClustered *p_owner);
		void _apply(const PackedByteArray &p_data, uint32_t p_count);
	};

	GdrShadowBoundsReadback *gdr_shadow_bounds_readback = nullptr; ///< Async read-back callback object.
	bool gdr_shadow_bounds_read_pending = false; ///< True while an async read-back is in flight.
	RID gdr_element_desc_buffers[RENDER_LIST_MAX];
	RID gdr_dirty_instance_buffer;
	RID gdr_dirty_surface_buffer;
	RID gdr_dirty_bounds_buffer;
	uint32_t gdr_instance_meta_capacity = 0;
	uint32_t gdr_instance_aabb_capacity = 0;
	uint32_t gdr_surface_meta_capacity = 0;
	uint32_t gdr_aabb_surface_profile_capacity = 0;
	uint32_t gdr_aabb_bone_entry_capacity = 0;
	uint32_t gdr_element_desc_capacity = 0;
	uint32_t gdr_dirty_instance_capacity = 0;
	uint32_t gdr_dirty_surface_capacity = 0;
	uint32_t gdr_dirty_bounds_capacity = 0;
	uint64_t gdr_prep_buffer_generation = 0;
	RID gdr_prep_uniform_sets[RENDER_LIST_MAX];
	RID gdr_prep_uniform_set_outputs[RENDER_LIST_MAX];
	uint64_t gdr_prep_uniform_set_generations[RENDER_LIST_MAX] = {};
	LocalVector<uint32_t> gdr_instance_free_ids;
	LocalVector<uint32_t> gdr_surface_free_ids;
	LocalVector<GeometryInstanceForwardClustered *> gdr_instance_owners;
	LocalVector<GeometryInstanceSurfaceDataCache *> gdr_surface_owners;
	LocalVector<uint8_t> gdr_instance_alive;
	LocalVector<uint32_t> gdr_dirty_instance_ids;
	SpinLock gdr_dirty_instance_lock; ///< Serialises dirty-instance id pushes from parallel dirty-update workers.
	LocalVector<uint32_t> gdr_dirty_surface_ids;
	LocalVector<uint32_t> gdr_dirty_bounds_ids;
	LocalVector<uint8_t> gdr_surface_alive;
	LocalVector<GdrDirtyInstance> gdr_dirty_instance_upload;
	LocalVector<GdrDirtySurface> gdr_dirty_surface_upload;
	LocalVector<GdrDirtyBounds> gdr_dirty_bounds_upload; ///< Staged dirty local-AABB entries for the GPU spatial pass.
	bool gdr_spatial_bounds_tracking = false; ///< True while dirty-instance updates should record local-AABB changes for the GPU spatial stage.
	bool gdr_spatial_bounds_prev_tracking = false; ///< Previous frame's tracking state for one-shot seeding.
	LocalVector<GdrElementDesc> gdr_element_desc_upload;
	LocalVector<GdrElementDesc> gdr_element_desc_gpu_shadows[RENDER_LIST_MAX]; ///< Last uploaded descriptors per render list.
	bool gdr_element_desc_gpu_valid[RENDER_LIST_MAX] = {}; ///< True when each list's GPU descriptor buffer matches its shadow copy.
	uint64_t gdr_render_list_signature[RENDER_LIST_MAX] = {}; ///< Per-list layout signature from descriptor build.
	uint64_t gdr_render_list_signature_frame[RENDER_LIST_MAX] = {}; ///< Frame that produced the signature.
	bool gdr_render_list_signature_valid[RENDER_LIST_MAX] = {}; ///< True when signature was built this frame.
	uint64_t gdr_render_list_prev_signature[RENDER_LIST_MAX] = {}; ///< Previous frame's layout signature.
	uint64_t gdr_render_list_prev_generation[RENDER_LIST_MAX] = {}; ///< Generation paired with prev signature.
	bool gdr_render_list_signature_stable[RENDER_LIST_MAX] = {}; ///< True when layout matched the previous frame.
	bool gdr_render_list_gpu_lod_active[RENDER_LIST_MAX] = {}; ///< True when the list used GPU LOD selection and LOD-masked layout hashing.
	bool gdr_gpu_lod_announced[RENDER_LIST_MAX] = {}; ///< One-shot debug-validation log guard for activated GPU LOD lists.
	bool gdr_gpu_lod_reject_announced[RENDER_LIST_MAX] = {}; ///< Temporary one-shot log guard for GPU LOD list rejection.
	bool gdr_scene_camera_orthogonal = false; ///< True when the current render list uses an orthogonal camera (GPU LOD fallback).
	bool gdr_gpu_lod_build = false; ///< True while building a cached stream whose commands select LOD on the GPU.
	bool gdr_lod_stream_unsafe = false; ///< Debug/validation guard: cached GPU-LOD stream contained a LOD-bearing fallback item.
	bool gdr_gpu_culling_scene_active = false; ///< True when the opaque layout is stable enough to bypass CPU culling.
	bool gdr_shadow_pass_present = false; ///< True when the current frame has at least one shadow pass (CPU shadow culling active).
	uint64_t gdr_layout_generation = 1; ///< Bumped when per-surface layout/descriptor-affecting fields change.
	uint64_t gdr_layout_generation_cached[RENDER_LIST_MAX] = {}; ///< Layout generation used for each cached GPU-LOD layout.
	uint64_t gdr_layout_state_generation_cached[RENDER_LIST_MAX] = {}; ///< Draw-state generation used for each cached layout.
	LocalVector<GeometryInstanceSurfaceDataCache *> gdr_layout_elements_shadow[RENDER_LIST_MAX]; ///< Cached sorted element order per GPU-LOD list.
	uint32_t gdr_layout_draw_calls[RENDER_LIST_MAX] = {}; ///< Cached draw-group count per GPU-LOD list.
	bool gdr_layout_cache_valid[RENDER_LIST_MAX] = {}; ///< True when a list's cached GPU-LOD layout is reusable.
	bool gdr_descriptor_build_reused = false; ///< Set when _gdr_build_element_descriptors reused the cached layout.
	uint32_t gdr_signature_unstable_frames = 0; ///< Consecutive frames with a changing render-list layout.
	uint64_t gdr_signature_backoff_until_frame = 0; ///< Frame until which layout hashing is paused.
	uint64_t gdr_render_state_generation = 1; ///< Bumped on structural draw-state changes.
	uint64_t gdr_last_mesh_cache_generation = 0; ///< Last global MeshStorage surface cache generation seen by render lists.
	uint64_t gdr_last_skeleton_atlas_buffer_generation = 0; ///< Last skeleton atlas buffer generation seen by render lists.

	/** Maximum LOD levels tracked by the persistent render-list layout cache. */
	static constexpr uint32_t GDR_RENDER_LIST_MAX_LOD_LEVELS = 16;

	/**
	 * One cached instance entry in the persistent opaque render-list layout.
	 *
	 * Purpose: Stores the per-instance skeleton RID-independent data needed to
	 * reproduce `_fill_render_list`'s animation-LOD visibility/level publishing
	 * without walking every surface on cached frames. The LOD edge thresholds
	 * aggregate all surface LOD edge lengths so the effective minimum LOD
	 * matches `mesh_surface_get_lod()` across the instance's parts.
	 * Parameters: N/A (plain cache record).
	 * Side effects: Rewritten when the persistent layout cache is rebuilt.
	 * Thread safety: Render-thread only.
	 * Performance: Fixed 64-byte array per instance; evaluated in O(lod cap).
	 * Limitations: Only valid while the owning layout cache generations match;
	 * lod_level_cap is capped at GDR_RENDER_LIST_MAX_LOD_LEVELS.
	 */
	struct GdrRenderListInstanceEntry {
		GeometryInstanceForwardClustered *instance = nullptr; ///< Cached geometry instance pointer.
		float lod_required_edge[GDR_RENDER_LIST_MAX_LOD_LEVELS] = {}; ///< Level k required edge length (index k-1).
		uint32_t lod_level_cap = 0; ///< Maximum selectable LOD level across all surfaces.
		uint32_t instance_count = 0; ///< Cached draw instance count (MultiMesh visible instances; 1 for meshes).
		RID transforms_uniform_set; ///< Cached transform uniform set (MultiMesh buffer/pool replacement detection).
		bool has_surfaces = false; ///< True when the instance has at least one surface cache.
		bool is_dynamic = false; ///< Cached dynamic classification used for flags/motion membership validation.
		bool mirror = false; ///< Cached negative-determinant mirror state used for descriptor validation.
	};

	/**
	 * Per-part LOD thresholds cached for animation-LOD refresh.
	 *
	 * Purpose: Kept in a separate array from the compact part-instance pointer
	 * list so the visibility pass streams only pointers and touches these
	 * thresholds for visible parts (and only when screen LOD thresholds are
	 * active).
	 */
	struct GdrRenderListAnimationLodLod {
		float lod_required_edge[GDR_RENDER_LIST_MAX_LOD_LEVELS] = {}; ///< Copied per-level required edge thresholds.
		uint32_t lod_level_cap = 0; ///< Maximum selectable LOD level for this instance.
	};

	/**
	 * One skeleton group of cached animation-LOD parts.
	 *
	 * Purpose: Groups parts sharing a skeleton RID so the refresh loop computes
	 * the exact per-part visibility/minimum LOD and touches the skeleton once.
	 */
	struct GdrRenderListAnimationLodGroup {
		RID skeleton_rid; ///< Renderer skeleton RID shared by the group's parts.
		uint32_t first_part = 0; ///< First index in animation_lod_parts.
		uint32_t part_count = 0; ///< Number of parts in the group.
	};

	/**
	 * Persistent opaque render-list layout cache (`gpu_render_list` stage).
	 *
	 * Purpose: Lets `_fill_render_list` skip its 10K-instance/102K-surface scan
	 * and the opaque/motion list sorts when GPU LOD makes camera-dependent
	 * LOD/depth ordering irrelevant and no layout-affecting input changed.
	 * Cached frames still refresh alpha-owner depths (alpha sorting), event-
	 * tracked transform rollovers and dirty spatial bounds, animation-LOD
	 * visibility/levels and cached render-info primitive totals, and restore
	 * the cached alpha traversal order before sorting so alpha tie ordering
	 * matches the full fill.
	 * Parameters: N/A (plain cache record).
	 * Side effects: Owns cached instance entries, validation snapshots and
	 * alpha traversal order.
	 * Thread safety: Render-thread only.
	 * Performance: Validity check is an O(instances) pointer compare; cached
	 * frame refresh is O(alpha elements + pending events + animation-LOD
	 * instances * lod cap) instead of O(instances * surfaces).
	 * Limitations: Only built for non-orthogonal opaque color fills without
	 * fade/lightmap/voxel-GI/GI instances; layout-affecting field changes are
	 * tracked by generation bumps and entries without a permanent dynamic
	 * source are additionally validated per frame. Any mismatch falls back to
	 * the exact original fill path. Reported visible primitives are the cached
	 * full-fill estimate until the next cache rebuild.
	 */
	struct GdrPersistentRenderListLayout {
		bool valid = false; ///< True when the cached layout can be reused.
		uint64_t epoch = 0; ///< Membership epoch stamped into cached instances for pending event filtering.
		uint64_t layout_generation = 0; ///< gdr_layout_generation the cache was built with.
		uint64_t state_generation = 0; ///< gdr_render_state_generation the cache was built with.
		uint64_t input_generation = 0; ///< gdr_list_input_generation the cache was built with.
		float lod_distance_multiplier = 0.0f; ///< Scene LOD multiplier at cache build.
		float screen_mesh_lod_threshold = 0.0f; ///< Scene mesh LOD threshold at cache build.
		uint64_t visible_primitives_delta = 0; ///< Visible primitive count added by the cached full fill.
		bool using_motion_pass = false; ///< Motion-pass flag at cache build.
		bool track_animation_lod = false; ///< Animation-LOD publish state at cache build.
		LocalVector<GdrRenderListInstanceEntry> instances; ///< Cached instances in traversal order.
		LocalVector<GdrRenderListAnimationLodGroup> animation_lod_groups; ///< Skinned-instance groups keyed by skeleton RID.
		LocalVector<GeometryInstanceForwardClustered *> animation_lod_part_instances; ///< Compact skinned-instance pointer array for animation-LOD visibility.
		LocalVector<GdrRenderListAnimationLodLod> animation_lod_part_lods; ///< Per-part LOD thresholds parallel to animation_lod_part_instances.
		LocalVector<RenderGeometryInstance *> validation_instances; ///< Compact instance-order snapshot for base-pointer prefix validation.
		LocalVector<uint32_t> ephemeral_dynamic_indices; ///< Cached entry indices lacking a permanent dynamic source and needing per-frame checks.
		LocalVector<GeometryInstanceSurfaceDataCache *> alpha_traversal_order; ///< Alpha elements in traversal order before sorting.
	};

	/** Persistent opaque render-list layout cache state. */
	GdrPersistentRenderListLayout gdr_persistent_render_list_layout;
	/** Bumped when instance inputs that affect render-list fill output change. */
	uint64_t gdr_list_input_generation = 1;
	/** Monotonic counter used to stamp cached-instance membership epochs. */
	uint64_t gdr_render_list_cache_epoch_counter = 0;
	/** True when the current frame reused the persistent opaque render-list layout. */
	bool gdr_render_list_opaque_reused = false;
	/** Instances with a transform-status rollover pending, processed by cached fills by membership epoch. */
	SelfList<GeometryInstanceForwardClustered>::List gdr_pending_transform_list;
	/** Instances with a local-AABB change pending for spatial bounds upload, processed by cached fills by membership epoch. */
	SelfList<GeometryInstanceForwardClustered>::List gdr_bounds_dirty_list;
	/** Serialises cached-layout event-list mutations from parallel dirty-update workers and render-thread processing. */
	SpinLock gdr_render_list_event_lock;

	/**
	 * Returns whether the persistent render-list layout stage may run.
	 *
	 * Purpose: Central capability gate for `gpu_render_list`; requires float
	 * builds, the stage switch, GPU LOD readiness and a non-orthogonal camera
	 * context (the caller checks camera state too).
	 * Parameters: None.
	 * Returns: true when the stage is enabled and GPU LOD prerequisites exist.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Double builds always report false.
	 */
	bool _gdr_render_list_cache_stage_ready() const;

	/**
	 * Invalidates the persistent render-list layout cache.
	 *
	 * Purpose: Clears cached validity, instance entries and alpha traversal
	 * order when the layout cannot be reused.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Frees cache vectors and marks valid=false.
	 * Thread safety: Render-thread only.
	 * Performance: O(cached instances) only on invalidation.
	 * Limitations: Does not modify render lists themselves.
	 */
	void _gdr_invalidate_render_list_cache();

	/**
	 * Attempts to reuse the cached opaque render-list layout for this frame.
	 *
	 * Purpose: Validates generations, pass parameters, camera-independent fill
	 * inputs and the cached instance pointer list. On success refreshes
	 * per-frame values the cached layout does not freeze (instance depths for
	 * alpha sorting, spatial dirty-bounds queueing, animation-LOD publishing
	 * and cached visible primitives) and returns true so `_fill_render_list`
	 * skips the full scan. On any mismatch returns false with no list changes
	 * (apart from benign cache invalidation) so the exact full fill runs.
	 * Parameters: p_render_data - current render data; p_pass_mode - pass mode
	 * being filled; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - fill
	 * parameters recorded at build time.
	 * Returns: true when the cached layout was reused; false to run full fill.
	 * Side effects: On success updates inst->depth, queues dirty bounds, touches
	 * animation-LOD skeleton snapshots, restores alpha traversal order and adds
	 * cached visible primitives to render_info.
	 * Thread safety: Render-thread only.
	 * Performance: O(instances * (1 + lod cap)) + O(alpha elements) copy.
	 * Limitations: Requires an exact match with the build-time layout state.
	 */
	bool _gdr_try_reuse_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass);

	/**
	 * Builds or invalidates the persistent opaque render-list layout cache.
	 *
	 * Purpose: Called at the end of a full opaque color fill (before opaque/
	 * alpha/motion sorting) to snapshot the eligible layout, per-instance LOD
	 * thresholds and alpha traversal order for subsequent cached frames.
	 * Parameters: p_render_data - current render data; p_pass_mode - fill pass
	 * mode; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - fill
	 * parameters; p_visible_primitives_delta - visible primitives added by the
	 * full fill; p_track_animation_lod - whether animation-LOD publishing ran.
	 * Returns: true when a reusable cache was built; false when invalidated.
	 * Side effects: Rewrites gdr_persistent_render_list_layout on success;
	 * marks it invalid on any ineligible input or instance.
	 * Thread safety: Render-thread only.
	 * Performance: O(instances + surfaces) only on cache-build frames.
	 * Limitations: Rejects fade, GI/lightmap instances, non-mesh base types and
	 * orthographic cameras; transform/AABB churn is handled by per-frame
	 * dynamic/flags/mirror validation in the reuse path.
	 */
	bool _gdr_try_cache_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass, uint64_t p_visible_primitives_delta, bool p_track_animation_lod);

	/**
	 * Fills one cached instance entry with its aggregated LOD thresholds.
	 *
	 * Purpose: Validates one geometry instance for persistent layout reuse and
	 * computes the per-level required edge lengths used to reproduce the
	 * effective minimum mesh LOD (`mesh_surface_get_lod()` across surfaces).
	 * Parameters: p_instance - instance to validate and cache; r_entry - output
	 * cache entry.
	 * Returns: true when the instance is eligible and r_entry was filled; false
	 * when the instance contains unsupported features (fade, lightmap, voxel GI,
	 * non-mesh base, recent transform, LOD level cap overflow).
	 * Side effects: Writes r_entry fields when returning true.
	 * Thread safety: Render-thread only.
	 * Performance: O(surfaces * lod cap) on cache-build frames only.
	 * Limitations: Requires non-null instance/surfaces; caller must check cache
	 * stage readiness.
	 */
	bool _gdr_build_cached_render_list_instance(GeometryInstanceForwardClustered *p_instance, GdrRenderListInstanceEntry &r_entry) const;

	/**
	 * Returns whether an instance has a permanent dynamic classification source.
	 *
	 * Purpose: Distinguishes entries whose `is_dynamic` value can only change
	 * through generation-tracked setters (mesh instance, skeleton or GPU
	 * attachment source) from ephemeral entries that may become dynamic or
	 * settle back through transform-status/recently-transformed state and
	 * therefore require per-frame flag validation.
	 * Parameters: p_instance - cached geometry instance; must be non-null.
	 * Returns: true when at least one permanent dynamic source is active.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Three RID validity checks.
	 * Limitations: Mirrors the non-ephemeral terms of
	 * _gdr_cached_instance_is_dynamic(); keep both in sync.
	 */
	bool _gdr_cached_instance_has_permanent_dynamic_source(const GeometryInstanceForwardClustered *p_instance) const;

	/**
	 * Recomputes an instance's dynamic classification for cached-layout checks.
	 *
	 * Purpose: Mirrors `_fill_render_list`'s `is_dynamic` rule (transform
	 * status, mesh instance, skeleton, attachment, recent-transform window and
	 * particle flags) so the cached layout can be invalidated when a transform
	 * or timing change would flip descriptor flags or motion-list membership.
	 * Parameters: p_instance - cached geometry instance; p_frame - current
	 * rasterizer frame number.
	 * Returns: true when the instance would be classified dynamic this frame.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Mirrors the current fill rule; keep in sync if that rule
	 * changes.
	 */
	bool _gdr_cached_instance_is_dynamic(const GeometryInstanceForwardClustered *p_instance, uint64_t p_frame) const;

	/**
	 * Recomputes an instance's expected fill flags for cached-layout checks.
	 *
	 * Purpose: Mirrors the non-GI, non-fade path of `_fill_render_list`'s
	 * `flags_cache` computation (base flags, non-uniform scale, full fade alpha
	 * and optional dynamic bit) so cached entries can detect any flag change
	 * without walking surfaces.
	 * Parameters: p_instance - cached geometry instance; p_using_motion_pass -
	 * whether the fill runs in motion-pass mode (dynamic bit omitted, uses
	 * motion membership instead); p_is_dynamic - dynamic classification value.
	 * Returns: Expected flags_cache value.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Valid only for instances accepted by the cache eligibility
	 * gate (no fade, lightmaps, VoxelGI or GI-buffer flags).
	 */
	uint32_t _gdr_cached_instance_expected_flags(const GeometryInstanceForwardClustered *p_instance, bool p_using_motion_pass, bool p_is_dynamic) const;

	/**
	 * Validates whether the persistent opaque render-list layout is reusable.
	 *
	 * Purpose: Checks stage readiness, pass/camera-independent parameters,
	 * layout/state/input generations, cached build parameters and the cached
	 * compact instance pointer order. Entries without a permanent dynamic
	 * source are additionally rechecked for dynamic/mirror/flags state; all
	 * other flag-affecting changes are tracked by generation bumps in instance
	 * setters. Mutates no render-list or instance state so a failure falls back
	 * to the exact full fill.
	 * Parameters: p_render_data - current render data; p_pass_mode - fill pass
	 * mode; p_using_sdfgi/p_using_opaque_gi/p_using_motion_pass - fill
	 * parameters.
	 * Returns: true when the cached layout may be reused this frame.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: O(instances) contiguous pointer compare plus O(ephemeral
	 * entries) per frame.
	 * Limitations: Mirrors the build-time eligibility and per-frame validation
	 * rules; keep in sync with `_fill_render_list`.
	 */
	bool _gdr_validate_cached_render_list_fill(const RenderDataRD *p_render_data, PassMode p_pass_mode, bool p_using_sdfgi, bool p_using_opaque_gi, bool p_using_motion_pass) const;

	/**
	 * Refreshes the parts of a reused cached layout that remain per-frame.
	 *
	 * Purpose: Processes transform-rollover and spatial dirty-bounds event
	 * lists filtered by the cached membership epoch, updates depths only for
	 * alpha-list owner instances (the only depth consumer when opaque/motion
	 * sorts are skipped) and touches animation-LOD visibility/levels from the
	 * cached thresholds. Restores no lists itself; the caller restores the
	 * cached alpha traversal order after this refresh.
	 * Parameters: p_scene_data - current scene camera/projection/LOD data;
	 * p_track_animation_lod - whether animation-LOD publishing runs;
	 * p_frame - rasterizer frame.
	 * Returns: Nothing.
	 * Side effects: Updates pending instances' previous transform/dirty state
	 * and queues bounds, updates alpha-owner depths and touches skeleton
	 * animation-LOD entries.
	 * Thread safety: Render-thread only.
	 * Performance: O(alpha elements + pending events + cached animation-LOD
	 * parts * lod cap).
	 * Limitations: Requires a prior successful validation of the cached layout.
	 */
	void _gdr_refresh_cached_render_list_frame(const RenderSceneDataRD *p_scene_data, bool p_track_animation_lod, uint64_t p_frame);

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
	void _gdr_queue_pending_transform_event(GeometryInstanceForwardClustered *p_instance);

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
	void _gdr_queue_pending_bounds_event(GeometryInstanceForwardClustered *p_instance);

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
	void _gdr_remove_pending_transform_event(GeometryInstanceForwardClustered *p_instance);

	/**
	 * Removes an instance from the dirty-bounds event list.
	 *
	 * Purpose: Thread-safe cleanup when bounds dirtiness is consumed by a fill
	 * or when the instance is freed.
	 * Parameters: p_instance - geometry instance to remove; ignored when null.
	 * Returns: Nothing.
	 * Side effects: Removes the element if currently linked, under the event
	 * list lock.
	 * Thread safety: Thread-safe; takes gdr_render_list_event_lock.
	 * Performance: One spinlock acquisition; no-op when not queued.
	 * Limitations: Caller must not access the instance concurrently with free.
	 */
	void _gdr_remove_pending_bounds_event(GeometryInstanceForwardClustered *p_instance);

	/**
	 * Refreshes depths of instances that own alpha-list elements.
	 *
	 * Purpose: Reproduces the full fill's `inst->depth` value for every owner
	 * of a cached alpha element so the caller's reverse-depth/priority alpha
	 * sort matches the full fill without computing depths for opaque/motion
	 * instances whose sorts are skipped.
	 * Parameters: p_scene_data - current scene camera data providing origin.
	 * Returns: Nothing.
	 * Side effects: Writes inst->depth for alpha owner instances.
	 * Thread safety: Render-thread only.
	 * Performance: O(alpha elements) with consecutive duplicate owners skipped.
	 * Limitations: Requires cache.alpha_traversal_order to be populated.
	 */
	void _gdr_refresh_cached_render_list_alpha_depths(const RenderSceneDataRD *p_scene_data);

	/**
	 * Refreshes animation-LOD visibility/levels for cached skinned instances.
	 *
	 * Purpose: Reproduces the full fill's animation-LOD snapshot touches from
	 * the compact per-skeleton cached part list and current camera LOD
	 * parameters so throttled animation scheduling stays identical when the
	 * render-list layout cache is reused. Parts are visited per skeleton; once
	 * a visible part reaches level 0 (the minimum) the remaining parts of that
	 * skeleton are skipped and the skeleton is touched once with the minimum
	 * visible level.
	 * Parameters: p_scene_data - current scene camera/LOD data.
	 * Returns: Nothing.
	 * Side effects: Touches MeshStorage skeleton animation-LOD publish state.
	 * Thread safety: Render-thread only.
	 * Performance: O(skinned parts * 6 frustum planes + visible parts * lod cap),
	 * with early exit for visible level-0 skeletons and no non-skinned scan;
	 * off-screen parts skip distance/LOD math entirely.
	 * Limitations: Runs only when the GPU animation and animation-LOD stages
	 * are active; camera frustum planes must remain available.
	 */
	void _gdr_refresh_cached_render_list_animation_lod(const RenderSceneDataRD *p_scene_data);

	/**
	 * Tests one cached skinned part AABB against the animation-LOD frustum.
	 *
	 * Purpose: Shared per-part visibility test for cached animation-LOD
	 * refresh. Uses precomputed per-plane vertex signs so the arithmetic stays
	 * bitwise equivalent to the original per-axis ternary corner selection
	 * without branching per plane.
	 * Parameters: p_aabb - instance transformed AABB; p_planes - six camera
	 * frustum planes; p_vertex_signs - per-plane corner sign vectors;
	 * p_frustum_valid - false skips the test (conservative visible).
	 * Returns: true when the AABB is not rejected by any frustum plane.
	 * Side effects: None.
	 * Thread safety: Render-thread only.
	 * Performance: Up to six plane tests, early exit on first rejection.
	 * Limitations: Requires six valid planes and matching sign vectors when
	 * p_frustum_valid is true.
	 */
	_FORCE_INLINE_ bool _gdr_animation_lod_part_visible(const AABB &p_aabb, const Plane *p_planes, const Vector3 *p_vertex_signs, bool p_frustum_valid) const;

	CullShaderRD gdr_cull_shader;
	RID gdr_cull_shader_version;
	RID gdr_cull_pipeline;
	GdrAnimAabbShaderRD gdr_anim_aabb_shader;
	RID gdr_anim_aabb_shader_version;
	RID gdr_anim_aabb_pipeline;
	RID gdr_anim_aabb_uniform_set;
	RID gdr_anim_aabb_uniform_atlas;
	RID gdr_anim_aabb_uniform_meta;
	RID gdr_anim_aabb_uniform_info;
	RID gdr_anim_aabb_uniform_profiles;
	RID gdr_anim_aabb_uniform_entries;
	RID gdr_anim_aabb_uniform_attachment;
	RID gdr_anim_aabb_uniform_global;
	RID gdr_anim_aabb_uniform_shadow; ///< Cached shadow-bounds binding for the AABB uniform set.

	/** Cached GPU AABB profile offsets for one mesh RID. */
	struct GdrMeshAabbProfileCache {
		uint64_t version = 0; ///< Mesh gpu_aabb_version the profile was built from.
		uint32_t surface_offset = 0; ///< First surface profile index.
		uint32_t surface_count = 0; ///< Number of surface profiles.
		bool valid = false; ///< True when the profile contains usable surfaces.
	};
	HashMap<RID, GdrMeshAabbProfileCache> gdr_mesh_aabb_cache;
	LocalVector<GdrAabbSurfaceProfile> gdr_aabb_surface_profiles;
	LocalVector<GdrAabbBoneEntry> gdr_aabb_bone_entries;
	bool gdr_aabb_profiles_dirty = false;
	uint64_t gdr_aabb_profile_generation = 1;
	uint64_t gdr_aabb_profile_generation_seen = 0;
	uint64_t gdr_aabb_skeleton_layout_generation_seen = 0;

	/**
	 * Returns/rebuilds the GPU AABB profile for one mesh RID.
	 *
	 * Purpose: Caches per-mesh surface AABB profile ranges and refreshes them
	 * when the mesh's surface version changes.
	 * Parameters: p_mesh - mesh RID; p_surface_offset/p_surface_count - output
	 * range into gdr_aabb_surface_profiles.
	 * Returns: true when a usable profile exists.
	 * Side effects: May append profile/bone entries and bump the profile
	 * generation, causing instances to be re-marked dirty.
	 * Thread safety: Render-thread only.
	 * Performance: O(surfaces * active bones) on first build/change; O(1) hit.
	 * Limitations: Uses MeshStorage's CPU AABB profile extraction rules.
	 */
	bool _gdr_get_mesh_aabb_profile(RID p_mesh, uint32_t &r_surface_offset, uint32_t &r_surface_count);

	/**
	 * Fills the static GPU AABB mapping for one GDR instance.
	 *
	 * Purpose: Captures skeleton atlas offset, mesh surface profile range and
	 * extra margin for the GPU animation AABB pass.
	 * Parameters: p_instance - GDR geometry instance; r_info - output record.
	 * Returns: Nothing.
	 * Side effects: May build a mesh profile.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) plus rare profile build.
	 * Limitations: Disabled for non-skinned or custom-AABB instances.
	 */
	void _gdr_fill_instance_aabb_info(const GeometryInstanceForwardClustered *p_instance, GdrAabbInstanceInfo &r_info);

	/**
	 * Uploads GPU AABB profile tables when they changed.
	 *
	 * Purpose: Pushes surface/bone AABB tables to persistent storage buffers.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: May create/grow buffers and upload arrays.
	 * Thread safety: Render-thread only.
	 * Performance: Skipped when profiles are unchanged.
	 * Limitations: Requires CPU profile arrays to be populated.
	 */
	void _gdr_upload_aabb_profiles();

	/**
	 * Returns the cached GPU animation AABB compute uniform set.
	 *
	 * Purpose: Binds skeleton atlas, instance metadata, instance AABB info and
	 * profile tables for the AABB compute pass.
	 * Parameters: None.
	 * Returns: Valid uniform set or invalid when a binding is unavailable.
	 * Side effects: May recreate the set when any bound RID changes.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) cache hit.
	 * Limitations: Requires MeshStorage skeleton atlas buffer.
	 */
	RID _gdr_get_anim_aabb_uniform_set();

	/**
	 * Dispatches the GPU animation AABB compute pass.
	 *
	 * Purpose: Computes local/world AABBs for skinned instances from the
	 * skeleton atlas and uploaded mesh profiles, writing GdrInstanceMeta so GPU
	 * culling/LOD consume exact GPU-animated bounds.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Uploads profiles if needed and records one compute dispatch.
	 * Thread safety: Render-thread only.
	 * Performance: One dispatch over gdr_instance_owners size when active.
	 * Limitations: Runs only when gpu_animation, spatial processing and GPU
	 * culling are active on the opaque list.
	 */
	void _gdr_dispatch_anim_aabb();
	/**
	 * Mirrors the GPU skinned world AABBs back to the CPU for shadow caster culling.
	 *
	 * Purpose: When GPU animation owns the skeletons and a shadow pass is present,
	 * the CPU cannot derive the animated instance AABB. This reads the AABB pass's
	 * world-bounds output buffer back (one frame behind) and stores each GDR
	 * instance's world AABB so `_scene_cull` can cull shadow casters with GPU
	 * bounds instead of stale CPU bounds.
	 * Parameters: p_count - number of dispatched instances (the buffer prefix read
	 * back).
	 * Returns: Nothing.
	 * Side effects: Fills each owner's gdr_shadow_world_min/max and validity flag;
	 * clears validity for slots the pass marked with the sentinel.
	 * Thread safety: Render-thread only.
	 * Performance: Issues one asynchronous, deferred buffer read of p_count*6
	 * floats per AABB-pass frame while shadow bounds are needed; at most one
	 * request is in flight, so no per-frame GPU stall.
	 * Limitations: Requires gdr_anim_aabb_shadow_buffer and a matching capacity;
	 * bounds lag the producing frame by one or more frames.
	 */
	void _gdr_readback_shadow_bounds(uint32_t p_count);

	/**
	 * Applies an asynchronously read-back shadow-bounds payload to owners.
	 *
	 * Purpose: Decodes the 6-float-per-instance world AABB payload produced by the
	 * AABB pass and stores it on each live owner so `_scene_cull` culls shadow
	 * casters with GPU bounds instead of stale CPU bounds.
	 * Parameters: p_data - raw bytes of p_count*6 floats; p_count - number of
	 * instances the payload covers (already capped to the buffer capacity).
	 * Returns: Nothing.
	 * Side effects: Writes each owner's gdr_shadow_world_min/max and validity;
	 * clears validity for slots the pass marked with the 1e30 sentinel; clears the
	 * read-pending flag.
	 * Thread safety: Render-thread only; called from the async read-back callback
	 * during the RD frame-end fence wait, sequentially with list fill.
	 * Performance: Linear over p_count; allocation-free.
	 * Limitations: Requires a payload of at least p_count*6*sizeof(float) bytes;
	 * shorter payloads are ignored.
	 */
	void _gdr_apply_shadow_bounds(const PackedByteArray &p_data, uint32_t p_count);
	/** True when the shadow-bounds mirror should run (GPU animation + shadows). */
	bool _gdr_should_read_shadow_bounds() const;
	LocalVector<GdrRenderListCacheEntry> gdr_render_list_cache[RENDER_LIST_MAX];
	uint32_t gdr_render_list_cache_next[RENDER_LIST_MAX] = {}; ///< Round-robin replacement slot per render list.
	LocalVector<GdrCullUniformEntry> gdr_cull_uniform_sets;
	LocalVector<GdrBinEntry> gdr_bin_entries[2]; ///< Compact opaque element bins (0 color, 1 depth).
	bool gdr_bin_available[2] = {}; ///< True when the current opaque fill built bins for the pass.

	/**
	 * Allocates a persistent instance metadata id and marks the instance dirty.
	 *
	 * Purpose: Assigns a stable GPU metadata slot to a geometry instance,
	 * reusing freed ids first.
	 * Parameters: p_instance - instance to register; must be non-null and have
	 * gdr_instance_id == UINT32_MAX.
	 * Returns: The allocated id.
	 * Side effects: Updates the owner/alive tables, writes p_instance's id and
	 * dirty flag, and queues the instance for metadata upload.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) fast path; appends to vectors when the id table grows.
	 * Limitations: Do not call for an instance that already has an id.
	 */
	uint32_t _gdr_alloc_instance_id(GeometryInstanceForwardClustered *p_instance);

	/**
	 * Allocates a persistent surface metadata id.
	 *
	 * Purpose: Assigns a stable GPU metadata slot to a surface cache, reusing
	 * freed ids first.
	 * Parameters: None.
	 * Returns: The allocated id (initially not alive/owned; caller registers).
	 * Side effects: Appends to the owner/alive tables when the id table grows.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) fast path.
	 * Limitations: Caller must set the surface id, owner and alive state and
	 * mark it dirty.
	 */
	uint32_t _gdr_alloc_surface_id();

	/**
	 * Releases an instance metadata id for reuse.
	 *
	 * Purpose: Recycles GPU metadata slots when a geometry instance is freed.
	 * Parameters: p_id - id to release; UINT32_MAX or out-of-range is ignored.
	 * Returns: Nothing.
	 * Side effects: Clears owner/alive state and pushes the id onto the free
	 * list.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Stale dirty-list entries for the id are skipped by the
	 * alive check during upload collection.
	 */
	void _gdr_free_instance_id(uint32_t p_id);

	/**
	 * Releases a surface metadata id for reuse.
	 *
	 * Purpose: Recycles GPU metadata slots when a surface cache is freed.
	 * Parameters: p_id - id to release; UINT32_MAX or out-of-range is ignored.
	 * Returns: Nothing.
	 * Side effects: Clears owner/alive state and pushes the id onto the free
	 * list.
	 * Thread safety: Render-thread only.
	 * Performance: O(1).
	 * Limitations: Stale dirty-list entries are skipped by the alive check.
	 */
	void _gdr_free_surface_id(uint32_t p_id);

	/**
	 * Marks an instance as needing a metadata upload.
	 *
	 * Purpose: Deduplicates dirty tracking so each changed instance is uploaded
	 * at most once per frame.
	 * Parameters: p_instance - instance to mark; null or unregistered
	 * instances are ignored.
	 * Returns: Nothing.
	 * Side effects: Sets gdr_instance_dirty and appends its id to
	 * gdr_dirty_instance_ids when it was not already dirty.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) branch.
	 * Limitations: No-op until the instance has a GDR id.
	 */
	void _gdr_mark_instance_dirty(GeometryInstanceForwardClustered *p_instance);

	/**
	 * Marks a surface as needing a metadata upload.
	 *
	 * Purpose: Deduplicates dirty tracking for surface metadata.
	 * Parameters: p_surface - surface cache to mark; null or unregistered
	 * surfaces are ignored.
	 * Returns: Nothing.
	 * Side effects: Sets gdr_surface_dirty and appends its id to
	 * gdr_dirty_surface_ids when it was not already dirty.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) branch.
	 * Limitations: No-op until the surface has a GDR id.
	 */
	void _gdr_mark_surface_dirty(GeometryInstanceSurfaceDataCache *p_surface);

	/**
	 * Returns the surface's GDR id, allocating and registering one on first use.
	 *
	 * Purpose: Ensures every element's surface has a metadata slot before
	 * building descriptors.
	 * Parameters: p_surface - surface cache to ensure; must be non-null.
	 * Returns: Existing or newly allocated surface id.
	 * Side effects: May allocate an id, register owner/alive state and queue
	 * the surface as dirty.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) branch on the fast path.
	 * Limitations: None.
	 */
	uint32_t _gdr_ensure_surface_id(GeometryInstanceSurfaceDataCache *p_surface);

	/**
	 * Ensures all GPU prep buffers are large enough for the requested counts.
	 *
	 * Purpose: Grows persistent metadata/descriptor/dirty storage buffers as
	 * needed and invalidates dependent uniform sets; newly allocated metadata
	 * buffers are repopulated by marking all live entries dirty.
	 * Parameters: p_instances - required instance meta slots; p_surfaces -
	 * required surface meta slots; p_elements - required element descriptors;
	 * p_dirty_instances - required dirty-instance entries; p_dirty_surfaces -
	 * required dirty-surface entries; p_dirty_bounds - required dirty-bounds
	 * entries.
	 * Returns: Nothing.
	 * Side effects: May free/recreate storage buffers (instance/surface
	 * metadata, LOD profiles, descriptors, dirty instances/surfaces/bounds),
	 * invalidate per-list uniform sets, bump gdr_prep_buffer_generation and
	 * mark live metadata dirty.
	 * Thread safety: Render-thread only.
	 * Performance: Early-out when capacities suffice; grows powers of two.
	 * Limitations: Must be called before collecting dirty uploads so the
	 * reallocation marking is included.
	 */
	void _gdr_ensure_prep_buffers(uint32_t p_instances, uint32_t p_surfaces, uint32_t p_elements, uint32_t p_dirty_instances, uint32_t p_dirty_surfaces, uint32_t p_dirty_bounds);

	/**
	 * Frees a cached prep uniform set if it is still valid.
	 *
	 * Purpose: Safely releases cached uniform sets whose RID may already have
	 * been freed automatically as a dependency of a freed storage buffer.
	 * Parameters: r_uniform_set - uniform set RID to release and clear.
	 * Returns: Nothing.
	 * Side effects: Calls RenderingDevice::free_rid when the set is still owned
	 * and always clears the RID to null.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) ownership check.
	 * Limitations: Only for uniform sets created by
	 * _gdr_get_prep_uniform_set().
	 */
	void _gdr_free_prep_uniform_set(RID &r_uniform_set);

	/**
	 * Returns a uniform set binding the prep buffers and output instance buffer.
	 *
	 * Purpose: Caches one compute uniform set per render list, rebuilding it
	 * when the output buffer or any prep buffer generation changes.
	 * Parameters: p_render_list - render list selecting the cache slot;
	 * p_output_buffer - current dynamic instance buffer RID for that list.
	 * Returns: A valid uniform set RID (or invalid if creation failed).
	 * Side effects: May free and recreate the cached uniform set.
	 * Thread safety: Render-thread only.
	 * Performance: O(1) on cache hit; one uniform_set_create on change.
	 * Limitations: Requires all prep buffers to exist (see
	 * _gdr_ensure_prep_buffers()).
	 */
	RID _gdr_get_prep_uniform_set(RenderListType p_render_list, RID p_output_buffer);

	/**
	 * Attempts to reuse the cached GPU-LOD render-list layout.
	 *
	 * Purpose: On stable animated layouts the element order, descriptor fields
	 * and draw-state generation are unchanged, so the per-element descriptor
	 * build, repeat grouping and layout hashing can be skipped entirely while
	 * GPU LOD/culling keeps selecting LOD and visibility per frame.
	 * Parameters: p_render_list - render-list slot; p_offset - descriptor
	 * fill offset (must be 0); p_element_total - element count; p_render_info -
	 * optional render info counters updated with the cached draw-group count.
	 * Returns: true when the cached layout was reused.
	 * Side effects: Updates signature-frame/valid/stable flags, scene-active
	 * state for the opaque list and gdr_descriptor_build_reused.
	 * Thread safety: Render-thread only.
	 * Performance: One memcmp over the element pointer array plus a few scalar
	 * checks; skips the per-element descriptor/hash loop.
	 * Limitations: Only for full-range lists whose previous build activated
	 * GPU LOD and whose layout/state generations are unchanged.
	 */
	bool _gdr_try_reuse_gpu_lod_layout(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total, int *p_render_info);

	/**
	 * Builds per-element descriptors and repeat counts for a render-list range.
	 *
	 * Purpose: Scans the element range, assigns GDR ids, fills the descriptor
	 * upload array and computes identical element_info/repeat grouping to the
	 * CPU path. When GPU LOD is active and the cached layout is unchanged, the
	 * per-element build and signature hash are skipped and only the cached
	 * draw-group count is reported.
	 * Parameters: p_render_list - render list being prepared; p_offset - first
	 * element offset; p_element_total - number of elements in this fill;
	 * p_render_info - optional render-info counters to update.
	 * Returns: Nothing.
	 * Side effects: Allocates ids, appends dirty ids, writes element_info and
	 * gdr_element_desc_upload; updates GPU-LOD layout/signature caches.
	 * Thread safety: Render-thread only.
	 * Performance: Hot path; two-step prefetch pipeline over sorted elements.
	 * Limitations: Caller must have resized rl->element_info and
	 * gdr_element_desc_upload to cover p_offset + p_element_total.
	 */
	void _gdr_build_element_descriptors(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total, int *p_render_info);

	/**
	 * Collects dirty instance metadata into the upload array.
	 *
	 * Purpose: Packs changed instance state into GdrDirtyInstance entries and
	 * clears dirty flags/lists.
	 * Parameters: None (reads gdr_dirty_instance_ids and owner tables).
	 * Returns: Nothing.
	 * Side effects: Clears gdr_dirty_instance_ids, clears instance dirty flags,
	 * fills gdr_dirty_instance_upload.
	 * Thread safety: Render-thread only.
	 * Performance: Linear in dirty instance count; skips stale/freed ids.
	 * Limitations: Caller must have ensured dirty buffer capacity first.
	 */
	void _gdr_collect_dirty_instances();

	/**
	 * Collects dirty surface metadata into the upload array.
	 *
	 * Purpose: Packs changed surface state into GdrDirtySurface entries
	 * (surface metadata plus its static GPU LOD profile) and clears dirty
	 * flags/lists.
	 * Parameters: None (reads gdr_dirty_surface_ids and owner tables).
	 * Returns: Nothing.
	 * Side effects: Clears gdr_dirty_surface_ids, clears surface dirty flags,
	 * fills gdr_dirty_surface_upload.
	 * Thread safety: Render-thread only.
	 * Performance: Linear in dirty surface count; skips stale/freed ids.
	 * Limitations: Caller must have ensured dirty buffer capacity first.
	 */
	void _gdr_collect_dirty_surfaces();

	/**
	 * Fills the static GPU LOD profile for a surface cache element.
	 *
	 * Purpose: Copies the matching Mesh::Surface LOD edge lengths and
	 * combined-index-buffer ranges into a profile record uploaded alongside
	 * the surface metadata slot so cull.glsl can reproduce
	 * mesh_surface_get_lod() on the GPU.
	 * Parameters: p_surface - surface cache element owning the mesh surface;
	 * r_profile - destination profile record (zero-filled when unsupported).
	 * Returns: Nothing.
	 * Side effects: Writes r_profile; may call MeshStorage accessors.
	 * Thread safety: Render-thread only.
	 * Performance: O(number of LODs); only runs when surface metadata is dirty.
	 * Limitations: Unsupported surfaces store level_count = 0 so the shader
	 * leaves the command's index range untouched.
	 */
	void _gdr_fill_surface_lod_profile(const GeometryInstanceSurfaceDataCache *p_surface, GdrLodProfile &r_profile) const;

	/**
	 * Uploads collected dirty metadata and element descriptors to the GPU.
	 *
	 * Purpose: Performs the host-to-GPU buffer updates before compute dispatch,
	 * skipping the descriptor upload when the descriptors are unchanged from the
	 * previous frame (common in static scenes).
	 * Parameters: p_render_list - render list whose descriptor buffer is
	 * updated; p_descriptor_count - number of element descriptors to upload.
	 * Returns: Nothing.
	 * Side effects: Calls buffer_update on dirty-instance, dirty-surface,
	 * dirty-bounds and descriptor buffers when non-empty/changed.
	 * Thread safety: Render-thread only.
	 * Performance: Dirty updates skipped when empty; descriptor upload is one
	 * memcmp against the previous frame's copy on the fast path.
	 * Limitations: Requires upload arrays/buffers to be sized and populated.
	 */
	void _gdr_upload_prep_inputs(RenderListType p_render_list, uint32_t p_descriptor_count);

	/**
	 * Dispatches the instance-prep compute passes for a render-list fill.
	 *
	 * Purpose: Runs dirty scatter passes (modes 0/1/3), the GPU spatial
	 * world-AABB passes (mode 3 derives world bounds for changed local AABBs;
	 * mode 4 runs only when instance metadata changed) and the InstanceData
	 * build pass (mode 2) using the cached compute pipeline/uniform set.
	 * Parameters: p_render_list - render list; p_offset - output/descriptor base
	 * index for mode 2; p_element_total - number of elements to expand.
	 * Returns: Nothing.
	 * Side effects: Records compute dispatches writing metadata, spatial
	 * bounds and output instance buffers.
	 * Thread safety: Render-thread only.
	 * Performance: Up to five dispatches per fill; zero when nothing to do.
	 * Limitations: Requires prep buffers, pipeline and uniform set valid.
	 */
	void _gdr_dispatch_prep_compute(RenderListType p_render_list, uint32_t p_offset, uint32_t p_element_total);

	/**
	 * GPU implementation of per-element instance-data filling.
	 *
	 * Purpose: Replaces the CPU packing loop with descriptor generation,
	 * dirty-metadata uploads and compute expansion into the dynamic instance
	 * buffer, preserving CPU-path element_info/repeat semantics. Stable
	 * GPU-LOD layouts reuse their cached descriptors and skip the descriptor
	 * upload while still streaming dirty metadata and spatial bounds.
	 * Parameters: p_render_list - target render list; p_render_info - optional
	 * render info counters; p_offset - first element offset for append fills;
	 * p_max_elements - element count or -1 for the whole list.
	 * Returns: Nothing.
	 * Side effects: Writes element_info/repeats, updates GDR ids/dirty lists,
	 * uploads metadata/descriptors and dispatches compute into the instance
	 * buffer.
	 * Thread safety: Render-thread only.
	 * Performance: Removes per-element CPU InstanceData packing; adds buffer
	 * uploads and compute dispatches.
	 * Limitations: Float builds only; requires the dynamic instance buffer
	 * mapping lifecycle from grow_instance_buffer().
	 */
	void _gdr_instance_prep_fill(RenderListType p_render_list, int *p_render_info, uint32_t p_offset, int32_t p_max_elements);

	// These are not used in the Forward+ path, it has different light clustering tech.
	virtual uint32_t get_max_lights_total() override { return 0; }
	virtual uint32_t get_max_lights_per_mesh() override { return 0; }

	static void _geometry_instance_dependency_changed(Dependency::DependencyChangedNotification p_notification, DependencyTracker *p_tracker);
	static void _geometry_instance_dependency_deleted(const RID &p_dependency, DependencyTracker *p_tracker);

	SelfList<GeometryInstanceForwardClustered>::List geometry_instance_dirty_list;
	SelfList<GeometryInstanceSurfaceDataCache>::List geometry_surface_compilation_dirty_list;
	SelfList<GeometryInstanceSurfaceDataCache>::List geometry_surface_compilation_all_list;

	PagedAllocator<GeometryInstanceForwardClustered> geometry_instance_alloc;
	PagedAllocator<GeometryInstanceSurfaceDataCache> geometry_instance_surface_alloc;
	PagedAllocator<GeometryInstanceLightmapSH> geometry_instance_lightmap_sh;

	struct SurfacePipelineData {
		void *mesh_surface = nullptr;
		void *mesh_surface_shadow = nullptr;
		SceneShaderForwardClustered::ShaderData *shader = nullptr;
		SceneShaderForwardClustered::ShaderData *shader_shadow = nullptr;
		bool instanced = false;
		bool uses_opaque = false;
		bool uses_transparent = false;
		bool uses_depth = false;
		bool can_use_lightmap = false;
	};

	struct GlobalPipelineData {
		union {
			uint32_t key;

			struct {
				uint32_t texture_samples : 3;
				uint32_t use_reflection_probes : 1;
				uint32_t use_separate_specular : 1;
				uint32_t use_motion_vectors : 1;
				uint32_t use_normal_and_roughness : 1;
				uint32_t use_lightmaps : 1;
				uint32_t use_voxelgi : 1;
				uint32_t use_sdfgi : 1;
				uint32_t use_multiview : 1;
				uint32_t use_16_bit_shadows : 1;
				uint32_t use_32_bit_shadows : 1;
				uint32_t use_shadow_cubemaps : 1;
				uint32_t use_shadow_dual_paraboloid : 1;
			};
		};
	};

	GlobalPipelineData global_pipeline_data_compiled = {};
	GlobalPipelineData global_pipeline_data_required = {};

	typedef Pair<SceneShaderForwardClustered::ShaderData *, SceneShaderForwardClustered::ShaderData::PipelineKey> ShaderPipelinePair;

	void _update_global_pipeline_data_requirements_from_project();
	void _update_global_pipeline_data_requirements_from_light_storage();
	void _geometry_instance_add_surface_with_material(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, SceneShaderForwardClustered::MaterialData *p_material, uint32_t p_material_id, uint32_t p_shader_id, RID p_mesh);
	void _geometry_instance_add_surface_with_material_chain(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, SceneShaderForwardClustered::MaterialData *p_material, RID p_mat_src, RID p_mesh);
	void _geometry_instance_add_surface(GeometryInstanceForwardClustered *ginstance, uint32_t p_surface, RID p_material, RID p_mesh);
	void _geometry_instance_update(RenderGeometryInstance *p_geometry_instance);
	void _mesh_compile_pipeline_for_surface(SceneShaderForwardClustered::ShaderData *p_shader, void *p_mesh_surface, bool p_ubershader, bool p_instanced_surface, RSE::PipelineSource p_source, SceneShaderForwardClustered::ShaderData::PipelineKey &r_pipeline_key, Vector<ShaderPipelinePair> *r_pipeline_pairs = nullptr);
	void _mesh_compile_pipelines_for_surface(const SurfacePipelineData &p_surface, const GlobalPipelineData &p_global, RSE::PipelineSource p_source, Vector<ShaderPipelinePair> *r_pipeline_pairs = nullptr);
	void _mesh_generate_all_pipelines_for_surface_cache(GeometryInstanceSurfaceDataCache *p_surface_cache, const GlobalPipelineData &p_global);
	void _update_dirty_geometry_instances();
	void _update_dirty_geometry_pipelines();

	// Global data about the scene that can be used to pre-allocate resources without relying on culling.
	struct GlobalSurfaceData {
		bool screen_texture_used = false;
		bool normal_texture_used = false;
		bool depth_texture_used = false;
		bool sss_used = false;
	} global_surface_data;

	/* Render List */

	struct RenderList {
		LocalVector<GeometryInstanceSurfaceDataCache *> elements;
		LocalVector<RenderElementInfo> element_info;

		void clear() {
			elements.clear();
			element_info.clear();
		}

		//should eventually be replaced by radix

		struct SortByKey {
			_FORCE_INLINE_ bool operator()(const GeometryInstanceSurfaceDataCache *A, const GeometryInstanceSurfaceDataCache *B) const {
				return (A->sort.sort_key2 == B->sort.sort_key2) ? (A->sort.sort_key1 < B->sort.sort_key1) : (A->sort.sort_key2 < B->sort.sort_key2);
			}
		};

		/**
		 * Sort comparator for GPU-LOD lists.
		 *
		 * Purpose: Orders elements by material/shader/geometry while ignoring
		 * the animated LOD-index and depth-layer bits so the element order and
		 * repeat grouping stay stable across frames.
		 * Parameters: A/B - surface cache pointers to compare.
		 * Returns: true when A sorts before B.
		 * Side effects: None.
		 * Thread safety: Render-thread only.
		 * Performance: Two masks plus the same key compare as SortByKey.
		 * Limitations: Only used when GPU LOD selection is active.
		 */
		struct SortByKeyLodStable {
			_FORCE_INLINE_ bool operator()(const GeometryInstanceSurfaceDataCache *A, const GeometryInstanceSurfaceDataCache *B) const {
				const uint64_t mask = ~uint64_t(0xF0FFu);
				const uint64_t a1 = A->sort.sort_key1 & mask;
				const uint64_t b1 = B->sort.sort_key1 & mask;
				return (A->sort.sort_key2 == B->sort.sort_key2) ? (a1 < b1) : (A->sort.sort_key2 < B->sort.sort_key2);
			}
		};

		/**
		 * Sorts the render-list elements by material/geometry key.
		 *
		 * Purpose: Establishes draw order for opaque/motion/shadow lists.
		 * Parameters: p_ignore_lod_depth - use the GPU-LOD stable comparator
		 * that masks LOD-index and depth-layer bits.
		 * Returns: Nothing.
		 * Side effects: Sorts elements in place.
		 * Thread safety: Render-thread only.
		 * Performance: O(n log n).
		 * Limitations: GPU-LOD ordering changes repeat grouping for LOD-bearing
		 * surfaces, which are kept ungrouped in that mode.
		 */
		void sort_by_key(bool p_ignore_lod_depth = false) {
			if (p_ignore_lod_depth) {
				SortArray<GeometryInstanceSurfaceDataCache *, SortByKeyLodStable> sorter;
				sorter.sort(elements.ptr(), elements.size());
			} else {
				SortArray<GeometryInstanceSurfaceDataCache *, SortByKey> sorter;
				sorter.sort(elements.ptr(), elements.size());
			}
		}

		void sort_by_key_range(uint32_t p_from, uint32_t p_size) {
			SortArray<GeometryInstanceSurfaceDataCache *, SortByKey> sorter;
			sorter.sort(elements.ptr() + p_from, p_size);
		}

		struct SortByDepth {
			_FORCE_INLINE_ bool operator()(const GeometryInstanceSurfaceDataCache *A, const GeometryInstanceSurfaceDataCache *B) const {
				return (A->owner->depth < B->owner->depth);
			}
		};

		void sort_by_depth() { //used for shadows

			SortArray<GeometryInstanceSurfaceDataCache *, SortByDepth> sorter;
			sorter.sort(elements.ptr(), elements.size());
		}

		struct SortByReverseDepthAndPriority {
			_FORCE_INLINE_ bool operator()(const GeometryInstanceSurfaceDataCache *A, const GeometryInstanceSurfaceDataCache *B) const {
				return (A->sort.priority == B->sort.priority) ? (A->owner->depth > B->owner->depth) : (A->sort.priority < B->sort.priority);
			}
		};

		void sort_by_reverse_depth_and_priority() { //used for alpha

			SortArray<GeometryInstanceSurfaceDataCache *, SortByReverseDepthAndPriority> sorter;
			sorter.sort(elements.ptr(), elements.size());
		}

		_FORCE_INLINE_ void add_element(GeometryInstanceSurfaceDataCache *p_element) {
			elements.push_back(p_element);
		}
	};

	RenderList render_list[RENDER_LIST_MAX];

	virtual void _update_shader_quality_settings() override;

	/* Effects */

	RendererRD::TAA *taa = nullptr;
	RendererRD::FSR2Effect *fsr2_effect = nullptr;
	RendererRD::SSEffects *ss_effects = nullptr;

#ifdef METAL_MFXTEMPORAL_ENABLED
	RendererRD::MFXTemporalEffect *mfx_temporal_effect = nullptr;
#endif
	RendererRD::MotionVectorsStore *motion_vectors_store = nullptr;

	/* Cluster builder */

	ClusterBuilderSharedDataRD cluster_builder_shared;
	ClusterBuilderRD *current_cluster_builder = nullptr;

	/* SDFGI */
	void _update_sdfgi(RenderDataRD *p_render_data);

	/* Volumetric fog */
	RID shadow_sampler;

	void _update_volumetric_fog(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const Projection &p_cam_projection, const Transform3D &p_cam_transform, const Transform3D &p_prev_cam_inv_transform, RID p_shadow_atlas, int p_directional_light_count, bool p_use_directional_shadows, int p_positional_light_count, int p_voxel_gi_count, const PagedArray<RID> &p_fog_volumes);

	/* Render shadows */

	void _render_shadow_pass(RID p_light, RID p_shadow_atlas, int p_pass, const PagedArray<RenderGeometryInstance *> &p_instances, float p_lod_distance_multiplier = 0, float p_screen_mesh_lod_threshold = 0.0, bool p_open_pass = true, bool p_close_pass = true, bool p_clear_region = true, RenderingServerTypes::RenderInfo *p_render_info = nullptr, const Size2i &p_viewport_size = Size2i(1, 1), const Transform3D &p_main_cam_transform = Transform3D());
	void _render_shadow_begin();
	void _render_shadow_append(RID p_framebuffer, const PagedArray<RenderGeometryInstance *> &p_instances, const Projection &p_projection, const Transform3D &p_transform, float p_zfar, float p_bias, float p_normal_bias, bool p_reverse_cull_face, bool p_use_dp, bool p_use_dp_flip, bool p_use_pancake, float p_lod_distance_multiplier = 0.0, float p_screen_mesh_lod_threshold = 0.0, const Rect2i &p_rect = Rect2i(), bool p_flip_y = false, bool p_clear_region = true, bool p_begin = true, bool p_end = true, RenderingServerTypes::RenderInfo *p_render_info = nullptr, const Size2i &p_viewport_size = Size2i(1, 1), const Transform3D &p_main_cam_transform = Transform3D());
	void _render_shadow_process();
	void _render_shadow_end();

	/* Render Scene */
	void _process_ssao(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_buffers, const Projection *p_projections);
	void _process_ssil(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_buffers, const Projection *p_projections, const Transform3D &p_transform);
	void _process_ssr(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_environment, const RID *p_normal_slices, const Projection *p_projections, const Vector3 *p_eye_offsets, const Transform3D &p_transform);
	void _process_sscs(Ref<RenderSceneBuffersRD> p_render_buffers, const Projection *p_projections, const Transform3D &p_transform, const LocalVector<int> &p_contact_shadows, const RenderShadowData *p_render_shadows, float p_taa_frame_count);
	void _copy_framebuffer_to_ss_effects(Ref<RenderSceneBuffersRD> p_render_buffers, bool p_use_ssil, bool p_use_ssr);
	void _pre_opaque_render(RenderDataRD *p_render_data, bool p_use_ssao, bool p_use_ssil, bool p_use_ssr, bool p_use_sscs, bool p_use_gi, const RID *p_normal_roughness_slices, const RID *p_voxel_gi_buffer_slices);
	void _process_sss(Ref<RenderSceneBuffersRD> p_render_buffers, const Projection &p_camera);

	/* Debug */
	void _debug_draw_cluster(Ref<RenderSceneBuffersRD> p_render_buffers);

protected:
	/* setup */

	virtual RID _render_buffers_get_normal_texture(Ref<RenderSceneBuffersRD> p_render_buffers) override;
	virtual RID _render_buffers_get_velocity_texture(Ref<RenderSceneBuffersRD> p_render_buffers) override;

	virtual void environment_set_ssao_quality(RSE::EnvironmentSSAOQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) override;
	virtual void environment_set_ssil_quality(RSE::EnvironmentSSILQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) override;
	virtual void environment_set_ssr_half_size(bool p_half_size) override;
	virtual void environment_set_ssr_roughness_quality(RSE::EnvironmentSSRRoughnessQuality p_quality) override;

	virtual void sub_surface_scattering_set_quality(RSE::SubSurfaceScatteringQuality p_quality) override;
	virtual void sub_surface_scattering_set_scale(float p_scale, float p_depth_scale) override;

	/* Rendering */

	virtual void _render_scene(RenderDataRD *p_render_data, const Color &p_default_bg_color) override;
	virtual bool is_gdr_gpu_culling_active() const override;
	virtual bool gdr_get_animated_instance_bounds(const RenderGeometryInstance *p_instance, float r_min[3], float r_max[3]) const override;
	virtual void _render_buffers_debug_draw(const RenderDataRD *p_render_data) override;

	virtual void _render_material(const Transform3D &p_cam_transform, const Projection &p_cam_projection, bool p_cam_orthogonal, const PagedArray<RenderGeometryInstance *> &p_instances, RID p_framebuffer, const Rect2i &p_region, float p_exposure_normalization) override;
	virtual void _render_uv2(const PagedArray<RenderGeometryInstance *> &p_instances, RID p_framebuffer, const Rect2i &p_region) override;
	virtual void _render_sdfgi(Ref<RenderSceneBuffersRD> p_render_buffers, const Vector3i &p_from, const Vector3i &p_size, const AABB &p_bounds, const PagedArray<RenderGeometryInstance *> &p_instances, const RID &p_albedo_texture, const RID &p_emission_texture, const RID &p_emission_aniso_texture, const RID &p_geom_facing_texture, float p_exposure_normalization) override;
	virtual void _render_particle_collider_heightfield(RID p_fb, const Transform3D &p_cam_transform, const Projection &p_cam_projection, const PagedArray<RenderGeometryInstance *> &p_instances) override;

public:
	static RenderForwardClustered *get_singleton() { return singleton; }

	ClusterBuilderSharedDataRD *get_cluster_builder_shared() { return &cluster_builder_shared; }
	RendererRD::SSEffects *get_ss_effects() { return ss_effects; }

	/* callback from updating our lighting UBOs, used to populate cluster builder */
	virtual void setup_added_reflection_probe(const Transform3D &p_transform, const Vector3 &p_half_size) override;
	virtual void setup_added_light(const RSE::LightType p_type, const Transform3D &p_transform, float p_radius, float p_spot_aperture, const Vector2 &p_area_size) override;
	virtual void setup_added_decal(const Transform3D &p_transform, const Vector3 &p_half_size) override;

	virtual void base_uniforms_changed() override;

	/* SDFGI UPDATE */

	virtual void sdfgi_update(const Ref<RenderSceneBuffers> &p_render_buffers, RID p_environment, const Vector3 &p_world_position) override;
	virtual int sdfgi_get_pending_region_count(const Ref<RenderSceneBuffers> &p_render_buffers) const override;
	virtual AABB sdfgi_get_pending_region_bounds(const Ref<RenderSceneBuffers> &p_render_buffers, int p_region) const override;
	virtual uint32_t sdfgi_get_pending_region_cascade(const Ref<RenderSceneBuffers> &p_render_buffers, int p_region) const override;
	RID sdfgi_get_ubo() const { return gi.sdfgi_ubo; }

	/* GEOMETRY INSTANCE */

	virtual RenderGeometryInstance *geometry_instance_create(RID p_base) override;
	virtual void geometry_instance_free(RenderGeometryInstance *p_geometry_instance) override;

	virtual uint32_t geometry_instance_get_pair_mask() override;

	/* PIPELINES */

	virtual void mesh_generate_pipelines(RID p_mesh, bool p_background_compilation) override;
	virtual uint32_t get_pipeline_compilations(RSE::PipelineSource p_source) override;

	/* SHADER LIBRARY */

	virtual void enable_features(BitField<FeatureBits> p_feature_bits) override;
	virtual String get_name() const override;

	virtual bool free(RID p_rid) override;

	virtual void update() override;

	RenderForwardClustered();
	~RenderForwardClustered();
};
} // namespace RendererSceneRenderImplementation
