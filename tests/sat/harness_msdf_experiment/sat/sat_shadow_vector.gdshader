shader_type spatial;
// Direct-vector SAT experiment: no distance-field atlas; each fragment loops
// over the contour segments for its row/frame from RGBAF data textures.
// UV2.y packs row + tier*256 so single-atlas debug tier tints still work.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D cell_map : filter_nearest, repeat_disable;
uniform sampler2D segment_map : filter_nearest, repeat_disable;
uniform sampler2D tier_tints : filter_nearest, repeat_disable;
uniform int segments_w = 1024;
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
uniform vec3 lod_tint = vec3(0.0);
uniform float softness_texels = 0.0;

// Computes the shadow overlay for this fragment by evaluating the baked
// contour segments for the current phase and row (even-odd fill plus nearest
// segment distance), then converting the signed distance to coverage.
// Inputs: UV (normalized cell coordinates), UV2 (phase, row+tier*256),
// cell_map/segment_map/tier_tints textures and the softness/opacity uniforms.
// Outputs: ALBEDO = tier/lod tint, ALPHA = coverage * opacity.
void fragment() {
	float phase = fract(UV2.x + sat_phase_offset);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	float row_raw = UV2.y;
	int tier = int(floor(row_raw / 256.0 + 0.0001));
	int row = int(floor(row_raw - float(tier) * 256.0 + 0.5));
	vec3 tint = texelFetch(tier_tints, ivec2(clamp(tier, 0, 7), 0), 0).rgb;
	if (dot(tint, tint) < 1e-6) {
		tint = lod_tint;
	}
	int cell_idx = row * int(sat_frames) + int(frame);
	vec4 cell = texelFetch(cell_map, ivec2(cell_idx, 0), 0);
	int offset = int(cell.x);
	int count = int(cell.y);
	vec2 p = UV * cell.zw;
	bool inside = false;
	float min_d2 = 1e12;
	for (int i = 0; i < count; i++) {
		int idx = offset + i;
		ivec2 sp = ivec2(idx % segments_w, idx / segments_w);
		vec4 seg = texelFetch(segment_map, sp, 0);
		vec2 a = seg.xy;
		vec2 b = seg.zw;
		if ((a.y > p.y) != (b.y > p.y)) {
			float xint = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
			if (xint > p.x) {
				inside = !inside;
			}
		}
		vec2 pa = p - a;
		vec2 ba = b - a;
		float t = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-8), 0.0, 1.0);
		vec2 q = pa - ba * t;
		min_d2 = min(min_d2, dot(q, q));
	}
	float dist = sqrt(min_d2);
	float p_per_screen = max(length(fwidth(p)), 1e-5);
	float sd_texels = (inside ? 1.0 : -1.0) * dist;
	float texels_per_screen = 1.0 / max(p_per_screen, 1e-5);
	float coverage;
	if (softness_texels <= 0.001) {
		float sd_screen = sd_texels * texels_per_screen;
		coverage = clamp(sd_screen * 0.5 + 0.5, 0.0, 1.0);
	} else {
		float half_width = max(softness_texels, 0.75 / max(texels_per_screen, 1e-6));
		float x = clamp(sd_texels / half_width, -1.0, 1.0);
		coverage = clamp(0.5 + x * (1.5 - 0.5 * x * x), 0.0, 1.0);
	}
	ALBEDO = tint;
	ALPHA = clamp(coverage * opacity, 0.0, 1.0);
}
