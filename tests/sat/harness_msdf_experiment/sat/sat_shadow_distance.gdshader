shader_type spatial;
// Experimental SAT ground-shadow reconstruction from distance fields.
// Reuses Godot's MSDF coverage math (median + fwidth-based pixel width).
// Modes: 1 = SDF (BC4/R8), 2 = MSDF (RGBA8 RGB median),
//        3 = MTSDF alpha (BC4/R8 true SDF), 4 = MTSDF full (RGB median).
// UV2.y packs row + tier*256 so single-atlas debug tier tints still work.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform sampler2D rect_map : filter_nearest, repeat_disable;
uniform sampler2D tier_tints : filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(4096.0, 4096.0);
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
uniform vec3 lod_tint = vec3(0.0);
uniform int rep_mode = 1;
uniform float pixel_range = 8.0;
uniform float softness_texels = 0.0;
uniform int soft_mode = 0;

// Returns the MSDF median distance from an RGB sample.
// Inputs: r, g, b channel values from one atlas texel.
// Output: median distance value used as the coverage field (0..1).
float msdf_median(float r, float g, float b) {
	return max(min(r, g), min(max(r, g), b));
}

// Converts a signed distance field value into shadow coverage, applying the
// configured softness mode and pixel-width filtering.
// Inputs: field (sampled SDF/MSDF value), screen_per_texel (screen pixels per
// atlas texel), screen_per_range (screen pixels across pixel_range texels).
// Output: coverage in 0..1.
float compute_coverage(float field, float screen_per_texel, float screen_per_range) {
	float coverage;
	if (softness_texels <= 0.001) {
		float px_size = max(0.5 * screen_per_range, 1.0);
		coverage = clamp((field - 0.5) * px_size + 0.5, 0.0, 1.0);
	} else {
		float sd_texels = (field - 0.5) * pixel_range;
		float half_width = max(softness_texels, 0.5 / screen_per_texel);
		// Never exceed the stored field range or the clamped background
		// (field 0) would produce a visible rectangular halo.
		half_width = clamp(half_width, 0.0001, pixel_range * 0.5);
		float x = clamp(sd_texels / half_width, -1.0, 1.0);
		if (soft_mode == 2) {
			float t = x * 0.5 + 0.5;
			coverage = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
		} else {
			coverage = clamp(0.5 + x * (1.5 - 0.5 * x * x), 0.0, 1.0);
		}
	}
	return coverage;
}

// Computes the shadow overlay for this fragment from the reconstructed distance
// field at the current animation phase and logical row.
// Inputs: UV (normalized in-cell coordinates), UV2 (phase, row+tier*256),
// atlas/rect_map/tier_tints textures plus the representation, softness and
// opacity uniforms.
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
	vec2 uv_per_px = max(fwidth(uv), vec2(1e-7));
	vec2 screen_per_texel_vec = vec2(1.0) / atlas_size / uv_per_px;
	float screen_per_texel = max(dot(screen_per_texel_vec, vec2(1.0)), 1e-6);
	float screen_per_range = dot(vec2(pixel_range) / atlas_size, vec2(1.0) / uv_per_px);
	float coverage = compute_coverage(field, screen_per_texel, screen_per_range);
	ALBEDO = tint;
	ALPHA = clamp(coverage * opacity, 0.0, 1.0);
}
