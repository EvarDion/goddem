shader_type spatial;
// Goddem Bone VAT Milestone 7/benchmark MultiMesh skinning shader.
//
// Per-instance custom data x stores the avatar's initial normalized clip
// phase offset. The shared timeline phase is a material uniform advanced by the
// benchmark from the same clock used for SAT shadows. The vertex shader maps
// each instance to the nearest phase bucket row in the shared Bone VAT palette,
// reconstructing no bones on the CPU and applying 4-influence vertex skinning
// directly from the palette texture. Palette rows are grouped per compatible
// skeleton reference pose: pose_id = skeleton_row_base + bucket.
render_mode unshaded, cull_back;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform int phase_buckets = 64;
uniform int skeleton_row_base = 0;
uniform float timeline_phase = 0.0;
uniform float render_cull_radius = 0.0;
uniform vec3 albedo : source_color = vec3(0.76, 0.78, 0.82);

void vertex() {
	bool culled = false;
	if (render_cull_radius > 0.0) {
		vec2 instance_xz = MODEL_MATRIX[3].xz;
		vec2 delta = instance_xz - CAMERA_POSITION_WORLD.xz;
		culled = dot(delta, delta) > render_cull_radius * render_cull_radius;
	}
	if (culled) {
		VERTEX = vec3(0.0);
		NORMAL = vec3(0.0, 1.0, 0.0);
	} else {
		vec4 custom = INSTANCE_CUSTOM;
		float phase = fract(timeline_phase + custom.x);
		int bucket = int(floor(phase * float(phase_buckets) + 0.5)) % phase_buckets;
		int pose_id = skeleton_row_base + bucket;
		uvec4 bones = BONE_INDICES;
		vec4 weights = BONE_WEIGHTS;
		vec4 r0 = vec4(0.0);
		vec4 r1 = vec4(0.0);
		vec4 r2 = vec4(0.0);
		for (int i = 0; i < 4; i++) {
			float weight = weights[i];
			if (weight <= 0.0) {
				continue;
			}
			uint bone = bones[i];
			int base_x = int(bone) * 3;
			r0 += texelFetch(palette_tex, ivec2(base_x + 0, pose_id), 0) * weight;
			r1 += texelFetch(palette_tex, ivec2(base_x + 1, pose_id), 0) * weight;
			r2 += texelFetch(palette_tex, ivec2(base_x + 2, pose_id), 0) * weight;
		}
		vec4 point = vec4(VERTEX, 1.0);
		VERTEX = vec3(dot(r0, point), dot(r1, point), dot(r2, point));
		NORMAL = normalize(vec3(dot(r0.xyz, NORMAL), dot(r1.xyz, NORMAL), dot(r2.xyz, NORMAL)));
	}
}

void fragment() {
	ALBEDO = albedo;
}
