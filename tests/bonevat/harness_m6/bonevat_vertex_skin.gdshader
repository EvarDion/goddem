shader_type spatial;
// Goddem Bone VAT Milestone 2 prototype: vertex-shader skinning from a
// compute-reconstructed RGBA32F bone palette texture.
//
// Palette layout: width = bone_count * 3, height = pose_count. For bone b and
// pose p, texels (b*3 + 0..2, p) are the three affine rows of the skin matrix
// (world * inverse_bind) in skeleton space. BONE_INDICES/BONE_WEIGHTS are the
// mesh's raw skinning attributes; the engine does not pre-skin this mesh
// because the Bone VAT instance clears its Skin/Skeleton binding.
render_mode unshaded, cull_back;

uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform vec4 albedo : source_color = vec4(0.76, 0.78, 0.82, 1.0);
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
	ALBEDO = albedo.rgb;
}
