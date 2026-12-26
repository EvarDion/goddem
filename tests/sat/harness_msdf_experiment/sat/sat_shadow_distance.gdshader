shader_type spatial;
// Experimental SAT ground-shadow reconstruction from distance fields.
// Reuses Godot's MSDF coverage math (median + fwidth-based pixel width):
//   d(normalized) = distance_px / pixel_range + 0.5
// Modes: 1 = SDF (BC4/R8), 2 = MSDF (RGBA8 RGB median),
//        3 = MTSDF alpha (BC4/R8 true SDF), 4 = MTSDF full (RGB median).
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform sampler2D rect_map : filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(4096.0, 4096.0);
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
uniform vec3 lod_tint = vec3(0.0);
uniform int rep_mode = 1;
uniform float pixel_range = 8.0;
uniform float softness_px = 0.0;
uniform int soft_mode = 0;

float msdf_median(float r, float g, float b) {
	return max(min(r, g), min(max(r, g), b));
}

void fragment() {
	float phase = fract(UV2.x + sat_phase_offset);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	int row = int(floor(UV2.y + 0.5));
	vec4 cell_rect = texelFetch(rect_map, ivec2(row, 0), 0);
	vec2 cell = cell_rect.zw;
	vec2 local_px = clamp(UV * cell, vec2(0.5), max(cell - vec2(0.5), vec2(0.5)));
	vec2 uv = (cell_rect.xy + vec2(frame * cell.x, 0.0) + local_px) / atlas_size;
	vec4 sample = texture(atlas, uv);
	float field;
	if (rep_mode == 2 || rep_mode == 4) {
		field = msdf_median(sample.r, sample.g, sample.b);
	} else {
		field = sample.r;
	}
	// Same scale as Godot's canvas/StandardMaterial3D MSDF shader:
	// px_size = max(0.5 * dot(px_range / tex_size, 1 / fwidth(uv)), 1).
	vec2 uv_per_px = max(fwidth(uv), vec2(1e-7));
	float screen_per_range = dot(vec2(pixel_range) / atlas_size, vec2(1.0) / uv_per_px);
	float coverage;
	if (softness_px <= 0.001) {
		float px_size = max(0.5 * screen_per_range, 1.0);
		coverage = clamp((field - 0.5) * px_size + 0.5, 0.0, 1.0);
	} else {
		float sd_screen = (field - 0.5) * screen_per_range;
		if (soft_mode == 2) {
			float sigma = max(softness_px, 0.5);
			float outside = max(-sd_screen, 0.0);
			float g = exp(-0.5 * (outside * outside) / (sigma * sigma));
			coverage = mix(g, 1.0, step(0.0, sd_screen));
		} else {
			coverage = 1.0 - smoothstep(-1.0, max(softness_px, 1.0), -sd_screen);
		}
	}
	ALBEDO = lod_tint;
	ALPHA = clamp(coverage * opacity, 0.0, 1.0);
}
