shader_type spatial;
// Goddem Bone VAT Milestone 6 temporal SAT shadow prototype shader.
//
// Renders one logical SAT row (band * orientations + orientation) from a
// temporal_grid_v1 signed-distance atlas. Only the temporal dimension is
// interpolated: sample_mode 0 linearly blends adjacent SDF frames using the
// shared animation state's normalized phase, mode 1 uses the lower frame
// (existing SAT step-like baseline), mode 2 displays one fixed actual-pose
// frame. Yaw and elevation are selected outside the shader via row_index and
// atlas_size, never blended here.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform vec2 atlas_size = vec2(1536.0, 768.0);
uniform int tile_px = 96;
uniform int frame_count = 16;
uniform int row_index = 0;
uniform int sample_mode = 0;
uniform int fixed_frame = 0;
uniform int looping = 1;
uniform float timeline_phase = 0.0;
uniform float pixel_range = 8.0;
uniform float opacity = 0.85;
uniform vec3 shadow_color : source_color = vec3(0.0);

vec2 cell_uv(int frame, vec2 local_px) {
	float x = float(frame * tile_px) + local_px.x;
	float y = float(row_index * tile_px) + local_px.y;
	return vec2(x, y) / atlas_size;
}

float sample_field(int frame, vec2 local_px) {
	return texture(atlas, cell_uv(frame, local_px)).r;
}

void fragment() {
	vec2 local_px = clamp(UV * float(tile_px), vec2(0.5), vec2(float(tile_px) - 0.5));
	int frame0 = 0;
	int frame1 = 0;
	float alpha = 0.0;
	if (sample_mode == 2) {
		frame0 = clamp(fixed_frame, 0, frame_count - 1);
		frame1 = frame0;
	} else {
		float phase = timeline_phase;
		if (looping != 0) {
			phase = fract(phase);
			float scaled = phase * float(frame_count);
			float floor_scaled = floor(scaled);
			frame0 = int(floor_scaled) % frame_count;
			frame1 = (frame0 + 1) % frame_count;
			alpha = scaled - floor_scaled;
		} else {
			phase = clamp(phase, 0.0, 1.0);
			float scaled = phase * float(frame_count - 1);
			float floor_scaled = floor(scaled);
			frame0 = clamp(int(floor_scaled), 0, frame_count - 1);
			frame1 = min(frame0 + 1, frame_count - 1);
			alpha = frame0 == frame_count - 1 ? 0.0 : scaled - floor_scaled;
		}
	}
	float field0 = sample_field(frame0, local_px);
	float field = field0;
	if (sample_mode == 0) {
		float field1 = sample_field(frame1, local_px);
		field = mix(field0, field1, alpha);
	}
	// Normalized SDF: field 0.5 +/- 0.5 maps to -/+ pixel_range/2 texels.
	// Cross-fade across half a texel for stable silhouette coverage.
	float coverage = clamp((field - 0.5) * pixel_range + 0.5, 0.0, 1.0);
	ALBEDO = shadow_color;
	ALPHA = coverage * opacity;
}
