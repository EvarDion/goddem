shader_type spatial;
// Goddem Bone VAT 100K full-detail MultiMesh skinning shader.
//
// Skins source avatar mesh vertices (or rest-space rigid props baked with one
// attachment-bone weight) through the shared VAT palette and renders them with
// the original GLB vertex colours under Forward+ PBR lighting. The original
// avatar materials are vertex-colour albedo, roughness 0.85, metallic 0,
// specular 0.5 and double-sided culling, so no texture maps are required.
render_mode cull_disabled;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform int phase_buckets = 64;
uniform int skeleton_row_base = 0;
uniform float timeline_phase = 0.0;
uniform vec3 tint : source_color = vec3(1.0, 1.0, 1.0);
uniform float roughness : hint_range(0.0, 1.0) = 0.85;
uniform float metallic : hint_range(0.0, 1.0) = 0.0;
uniform float specular : hint_range(0.0, 1.0) = 0.5;

void vertex() {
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

void fragment() {
	if (!FRONT_FACING) {
		NORMAL = -NORMAL;
	}
	ALBEDO = COLOR.rgb * tint;
	ROUGHNESS = roughness;
	METALLIC = metallic;
	SPECULAR = specular;
}
