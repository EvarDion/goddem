#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

// Keep these layouts in sync with GdrInstanceMeta, GdrElementDesc,
// GdrLodProfile, GdrCullCommandTemplate and GdrIndirectCommand in
// render_forward_clustered.h.
struct InstanceMeta {
	float transform[12];
	float prev_transform[12];
	uint layer_mask;
	uint instance_uniforms_ofs;
	float lightmap_uv_scale[4];
	uint store_transform_cache;
	float aabb_min[4];
	float aabb_max[4];
	float world_aabb_min[4];
	float world_aabb_max[4];
	uint cull_flags;
	float lod_model_scale;
};

struct ElementDesc {
	uint instance_id;
	uint surface_id;
	uint flags;
	uint gi_offset;
};

struct LodProfile {
	uint level_count;
	uint pad[3];
	float edge_length[16];
	uint index_count[16];
	uint first_index[16];
};

struct CommandTemplate {
	uint index_count;
	uint instance_count;
	uint first_index;
	int vertex_offset;
	uint first_instance;
	uint element_index;
	uint repeat;
	uint pad;
};

struct IndirectCommand {
	uint index_count;
	uint instance_count;
	uint first_index;
	int vertex_offset;
	uint first_instance;
};

layout(set = 0, binding = 0, std430) readonly buffer InstanceMetaBuffer {
	InstanceMeta data[];
}
instance_meta;

layout(set = 0, binding = 1, std430) readonly buffer ElementDescBuffer {
	ElementDesc data[];
}
element_desc;

layout(set = 0, binding = 2, std430) readonly buffer CommandTemplateBuffer {
	CommandTemplate data[];
}
templates;

layout(set = 0, binding = 3, std430) buffer OutputCommands {
	IndirectCommand data[];
}
output_commands;

layout(set = 0, binding = 4, std430) readonly buffer LodProfileBuffer {
	LodProfile data[];
}
lod_profiles;

layout(push_constant, std430) uniform Params {
	vec4 planes[6];
	vec4 camera_pos;
	uint count;
	uint flags;
	float lod_distance_multiplier;
	float screen_mesh_lod_threshold;
}
params;

// Tests an AABB against the six camera planes using the same most-positive-
// vertex test as RendererSceneCull's InstanceBounds::in_frustum(). Returns
// false when the box is completely outside at least one plane.
bool aabb_in_frustum(vec3 p_min, vec3 p_max) {
	for (int i = 0; i < 6; i++) {
		vec4 plane = params.planes[i];
		vec3 p = vec3(
				plane.x > 0.0 ? p_min.x : p_max.x,
				plane.y > 0.0 ? p_min.y : p_max.y,
				plane.z > 0.0 ? p_min.z : p_max.z);
		if (dot(plane.xyz, p) - plane.w >= 0.0) {
			return false;
		}
	}
	return true;
}

// Selects the mesh surface LOD level using the same screen-size rule as
// mesh_surface_get_lod() and rewrites the command's index range into the
// surface's combined index buffer. Called only when GPU LOD is active for the
// command stream; elements without a GPU LOD profile keep the CPU-built range.
void apply_gpu_lod(inout IndirectCommand cmd, ElementDesc desc, InstanceMeta im) {
	LodProfile prof = lod_profiles.data[desc.surface_id];
	if (prof.level_count <= 1u) {
		return;
	}
	uint chosen = 0u;
	if (params.screen_mesh_lod_threshold > 0.0) {
		vec3 aabb_min;
		vec3 aabb_max;
		if ((params.flags & 1u) != 0u) {
			aabb_min = vec3(im.world_aabb_min[0], im.world_aabb_min[1], im.world_aabb_min[2]);
			aabb_max = vec3(im.world_aabb_max[0], im.world_aabb_max[1], im.world_aabb_max[2]);
		} else {
			aabb_min = vec3(im.aabb_min[0], im.aabb_min[1], im.aabb_min[2]);
			aabb_max = vec3(im.aabb_max[0], im.aabb_max[1], im.aabb_max[2]);
		}
		vec3 cam = params.camera_pos.xyz;
		vec3 surface_distance = max(vec3(0.0), max(aabb_min - cam, cam - aabb_max));
		float lod_distance = length(surface_distance);
		float distance_threshold = lod_distance * params.lod_distance_multiplier;
		for (uint i = 1u; i < prof.level_count; i++) {
			float screen_size = prof.edge_length[i] * im.lod_model_scale / distance_threshold;
			if (screen_size > params.screen_mesh_lod_threshold) {
				break;
			}
			chosen = i;
		}
	}
	cmd.index_count = prof.index_count[chosen];
	cmd.first_index = prof.first_index[chosen];
}

void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= params.count) {
		return;
	}

	CommandTemplate t = templates.data[idx];
	IndirectCommand cmd;
	cmd.index_count = t.index_count;
	cmd.instance_count = t.instance_count;
	cmd.first_index = t.first_index;
	cmd.vertex_offset = t.vertex_offset;
	cmd.first_instance = t.first_instance;

	if ((params.flags & 2u) != 0u) {
		ElementDesc lod_desc = element_desc.data[t.element_index];
		InstanceMeta lod_im = instance_meta.data[lod_desc.instance_id];
		apply_gpu_lod(cmd, lod_desc, lod_im);
	}

	// Repeated elements can span different instances with different bounds;
	// keep them visible conservatively so the image is identical to CPU culling.
	if (t.repeat == 1u) {
		ElementDesc desc = element_desc.data[t.element_index];
		InstanceMeta im = instance_meta.data[desc.instance_id];
		if ((im.cull_flags & 1u) == 0u) {
			vec3 aabb_min;
			vec3 aabb_max;
			if ((params.flags & 1u) != 0u) {
				aabb_min = vec3(im.world_aabb_min[0], im.world_aabb_min[1], im.world_aabb_min[2]);
				aabb_max = vec3(im.world_aabb_max[0], im.world_aabb_max[1], im.world_aabb_max[2]);
			} else {
				aabb_min = vec3(im.aabb_min[0], im.aabb_min[1], im.aabb_min[2]);
				aabb_max = vec3(im.aabb_max[0], im.aabb_max[1], im.aabb_max[2]);
			}
			if (!aabb_in_frustum(aabb_min, aabb_max)) {
				cmd.instance_count = 0u;
			}
		}
	}

	output_commands.data[idx] = cmd;
}
