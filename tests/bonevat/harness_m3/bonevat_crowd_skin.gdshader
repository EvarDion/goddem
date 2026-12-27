shader_type spatial;
// Goddem Bone VAT Milestone 3 crowd skinning shader with material/texture
// variation. Same palette/vertex-skinning layout as Milestone 2; different
// materials/textures can share the palette texture and pose_id because the
// palette comes from the shared compute pass, while appearance stays per
// material.
render_mode unshaded, cull_back;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform sampler2D albedo_tex : source_color, filter_linear, repeat_enable;
uniform vec4 tint : source_color = vec4(1.0);
instance uniform int pose_id = 0;

void vertex() {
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
	ALBEDO = texture(albedo_tex, UV).rgb * tint.rgb;
}
