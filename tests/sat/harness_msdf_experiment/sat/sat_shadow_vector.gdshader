shader_type spatial;
// Direct-vector SAT experiment: no distance-field atlas; each fragment loops
// over the contour segments for its row/frame from RGBAF data textures.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D cell_map : filter_nearest, repeat_disable;
uniform sampler2D segment_map : filter_nearest, repeat_disable;
uniform int segments_w = 1024;
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
uniform vec3 lod_tint = vec3(0.0);
uniform float softness_px = 0.0;

void fragment() {
	float phase = fract(UV2.x + sat_phase_offset);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	int row = int(floor(UV2.y + 0.5));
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
	float sd_screen = (inside ? 1.0 : -1.0) * dist / p_per_screen;
	float coverage;
	if (softness_px <= 0.001) {
		coverage = clamp(sd_screen * 0.5 + 0.5, 0.0, 1.0);
	} else {
		coverage = 1.0 - smoothstep(-1.0, max(softness_px, 1.0), -sd_screen);
	}
	ALBEDO = lod_tint;
	ALPHA = clamp(coverage * opacity, 0.0, 1.0);
}
