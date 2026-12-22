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
	uint cull_flags;
	uint pad;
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

struct DirtyInstance {
	uint id;
	InstanceMeta meta;
};

struct DirtySurface {
	uint id;
	SurfaceMeta meta;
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

layout(push_constant, std430) uniform Params {
	uint mode; // 0 = scatter dirty instances, 1 = scatter dirty surfaces, 2 = build instance data
	uint count;
	uint base_index;
	uint pad;
}
params;

void main() {
	uint idx = gl_GlobalInvocationID.x;
	if (idx >= params.count) {
		return;
	}

	if (params.mode == 0u) {
		uint id = dirty_instances.data[idx].id;
		instance_meta.data[id] = dirty_instances.data[idx].meta;
	} else if (params.mode == 1u) {
		uint id = dirty_surfaces.data[idx].id;
		surface_meta.data[id] = dirty_surfaces.data[idx].meta;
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
