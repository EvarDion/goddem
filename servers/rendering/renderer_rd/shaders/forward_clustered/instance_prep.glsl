#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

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

struct SurfaceMeta {
	float compressed_aabb_position[4];
	float compressed_aabb_size[3];
	uint material_feedback_index;
	float uv_scale[4];
};

struct ElementDesc {
	uint instance_id;
	uint surface_id;
	uint flags;
	uint gi_offset;
};

struct InstanceAabbInfo {
	uint atlas_offset;
	uint surface_offset;
	uint surface_count;
	uint flags;
	float extra_margin;
	float pad[3];
};

struct AttachmentInfo {
	uint flags;
	int bone_index;
	uint atlas_offset;
	uint pad0;
	float skeleton_world[12];
	float mesh_local[12];
	float lod_bias;
	float pad[3];
};

struct DirtyInstance {
	uint id;
	InstanceMeta meta;
	InstanceAabbInfo aabb;
	AttachmentInfo attachment;
};

// Keep in sync with GdrLodProfile (max levels = 16).
struct LodProfile {
	uint level_count;
	uint pad[3];
	float edge_length[16];
	uint index_count[16];
	uint first_index[16];
};

struct DirtySurface {
	uint id;
	SurfaceMeta meta;
	LodProfile lod;
};

struct DirtyBounds {
	uint id;
	float aabb_min[3];
	float aabb_max[3];
	uint pad;
};

struct InstanceData {
	float transform[12];
	float compressed_aabb_position[4];
	float compressed_aabb_size[3];
	uint material_feedback_index;
	float uv_scale[4];
	uint flags;
	uint instance_uniforms_ofs;
	uint gi_offset;
	uint layer_mask;
	float prev_transform[12];
	float lightmap_uv_scale[4];
};

layout(set = 0, binding = 0, std430) buffer InstanceMetaBuffer {
	InstanceMeta data[];
}
instance_meta;

layout(set = 0, binding = 1, std430) buffer SurfaceMetaBuffer {
	SurfaceMeta data[];
}
surface_meta;

layout(set = 0, binding = 2, std430) readonly buffer ElementDescBuffer {
	ElementDesc data[];
}
element_desc;

layout(set = 0, binding = 3, std430) buffer OutputInstanceData {
	InstanceData data[];
}
output_data;

layout(set = 0, binding = 4, std430) readonly buffer DirtyInstanceBuffer {
	DirtyInstance data[];
}
dirty_instances;

layout(set = 0, binding = 5, std430) readonly buffer DirtySurfaceBuffer {
	DirtySurface data[];
}
dirty_surfaces;

layout(set = 0, binding = 6, std430) readonly buffer DirtyBoundsBuffer {
	DirtyBounds data[];
}
dirty_bounds;

layout(set = 0, binding = 7, std430) buffer LodProfileBuffer {
	LodProfile data[];
}
lod_profiles;

layout(set = 0, binding = 8, std430) buffer InstanceAabbInfoBuffer {
	InstanceAabbInfo data[];
}
instance_aabb_info;

layout(set = 0, binding = 9, std430) buffer InstanceAttachmentBuffer {
	AttachmentInfo data[];
}
instance_attachment;

layout(push_constant, std430) uniform Params {
	uint mode; // 0 = scatter dirty instances, 1 = scatter dirty surfaces, 2 = build instance data, 3 = scatter dirty bounds, 4 = compute world AABBs
	uint count;
	uint base_index;
	uint pad;
}
params;

// Replicates Transform3D::xform(AABB) arithmetic from the transposed 3x4
// transform stored in InstanceMeta: world min/max corners of a local AABB.
void compute_world_aabb(vec3 local_min, vec3 local_max, float transform[12], out vec3 out_min, out vec3 out_max) {
	vec3 origin = vec3(transform[3], transform[7], transform[11]);
	vec3 tmin = origin;
	vec3 tmax = origin;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			float b = transform[i * 4 + j];
			float e = b * local_min[j];
			float f = b * local_max[j];
			if (e < f) {
				tmin[i] += e;
				tmax[i] += f;
			} else {
				tmin[i] += f;
				tmax[i] += e;
			}
		}
	}
	out_min = tmin;
	out_max = tmax;
}

void store_world_aabb(uint id) {
	InstanceMeta im = instance_meta.data[id];
	vec3 world_min;
	vec3 world_max;
	compute_world_aabb(vec3(im.aabb_min[0], im.aabb_min[1], im.aabb_min[2]), vec3(im.aabb_max[0], im.aabb_max[1], im.aabb_max[2]), im.transform, world_min, world_max);
	instance_meta.data[id].world_aabb_min[0] = world_min.x;
	instance_meta.data[id].world_aabb_min[1] = world_min.y;
	instance_meta.data[id].world_aabb_min[2] = world_min.z;
	instance_meta.data[id].world_aabb_min[3] = 0.0;
	instance_meta.data[id].world_aabb_max[0] = world_max.x;
	instance_meta.data[id].world_aabb_max[1] = world_max.y;
	instance_meta.data[id].world_aabb_max[2] = world_max.z;
	instance_meta.data[id].world_aabb_max[3] = 0.0;
}

void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= params.count) {
		return;
	}

	if (params.mode == 0u) {
		uint id = dirty_instances.data[idx].id;
		instance_meta.data[id] = dirty_instances.data[idx].meta;
		instance_aabb_info.data[id] = dirty_instances.data[idx].aabb;
		instance_attachment.data[id] = dirty_instances.data[idx].attachment;
	} else if (params.mode == 1u) {
		uint id = dirty_surfaces.data[idx].id;
		surface_meta.data[id] = dirty_surfaces.data[idx].meta;
		lod_profiles.data[id] = dirty_surfaces.data[idx].lod;
	} else if (params.mode == 3u) {
		DirtyBounds b = dirty_bounds.data[idx];
		InstanceMeta im = instance_meta.data[b.id];
		im.aabb_min[0] = b.aabb_min[0];
		im.aabb_min[1] = b.aabb_min[1];
		im.aabb_min[2] = b.aabb_min[2];
		im.aabb_min[3] = 0.0;
		im.aabb_max[0] = b.aabb_max[0];
		im.aabb_max[1] = b.aabb_max[1];
		im.aabb_max[2] = b.aabb_max[2];
		im.aabb_max[3] = 0.0;
		vec3 world_min;
		vec3 world_max;
		compute_world_aabb(vec3(b.aabb_min[0], b.aabb_min[1], b.aabb_min[2]), vec3(b.aabb_max[0], b.aabb_max[1], b.aabb_max[2]), im.transform, world_min, world_max);
		im.world_aabb_min[0] = world_min.x;
		im.world_aabb_min[1] = world_min.y;
		im.world_aabb_min[2] = world_min.z;
		im.world_aabb_min[3] = 0.0;
		im.world_aabb_max[0] = world_max.x;
		im.world_aabb_max[1] = world_max.y;
		im.world_aabb_max[2] = world_max.z;
		im.world_aabb_max[3] = 0.0;
		instance_meta.data[b.id] = im;
	} else if (params.mode == 4u) {
		store_world_aabb(idx);
	} else {
		uint out_index = params.base_index + idx;
		ElementDesc d = element_desc.data[out_index];
		InstanceMeta im = instance_meta.data[d.instance_id];
		SurfaceMeta sm = surface_meta.data[d.surface_id];

		InstanceData o;
		if (im.store_transform_cache != 0u) {
			for (int i = 0; i < 12; i++) {
				o.transform[i] = im.transform[i];
				o.prev_transform[i] = im.prev_transform[i];
			}
		} else {
			for (int i = 0; i < 12; i++) {
				o.transform[i] = 0.0;
				o.prev_transform[i] = 0.0;
			}
		}
		for (int i = 0; i < 4; i++) {
			o.compressed_aabb_position[i] = sm.compressed_aabb_position[i];
			o.uv_scale[i] = sm.uv_scale[i];
			o.lightmap_uv_scale[i] = im.lightmap_uv_scale[i];
		}
		for (int i = 0; i < 3; i++) {
			o.compressed_aabb_size[i] = sm.compressed_aabb_size[i];
		}
		o.material_feedback_index = sm.material_feedback_index;
		o.flags = d.flags;
		o.instance_uniforms_ofs = im.instance_uniforms_ofs;
		o.gi_offset = d.gi_offset;
		o.layer_mask = im.layer_mask;

		output_data.data[out_index] = o;
	}
}
