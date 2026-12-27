shader_type spatial;
// Terrain-conforming SAT ground-shadow reconstruction from distance fields.
// Each fixed avatar slot is a static grid; vertex() expands it from the
// per-entry slot_state texture and snaps every vertex onto the terrain
// triangle heightfield. Fragments outside the terrain mesh bounds are
// discarded. Reuses Godot's MSDF coverage math (median + fwidth-based pixel
// width). Modes: 1 = SDF (BC4/R8), 2 = MSDF (RGBA8 RGB median),
// 3 = MTSDF alpha (BC4/R8 true SDF), 4 = MTSDF full (RGB median).
// v_sat_meta.y packs row + tier*256 so single-atlas debug tier tints still work.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform sampler2D rect_map : filter_nearest, repeat_disable;
uniform sampler2D tier_tints : filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(4096.0, 4096.0);
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
uniform vec3 lod_tint = vec3(0.0);

uniform sampler2D slot_state : filter_nearest, repeat_disable;
uniform sampler2D heightmap : filter_nearest, repeat_disable;
uniform vec2 terrain_size = vec2(1.0);
uniform vec2 terrain_min = vec2(0.0);
uniform float terrain_cell = 1.0;
uniform float terrain_resolution = 0.0;
uniform float terrain_bias = 0.04;
uniform float render_cull_radius = 0.0;

varying vec2 v_sat_meta;
varying vec2 v_world_xz;

// Samples the terrain heightmap and returns the exact triangulated height at world XZ.
// Input: xz world horizontal position. Output: terrain Y in metres.
float terrain_height(vec2 xz) {
	int res = int(terrain_resolution + 0.5);
	vec2 grid = clamp((xz - terrain_min) / terrain_cell, vec2(0.0), vec2(float(res)));
	float gx = floor(grid.x);
	float gz = floor(grid.y);
	float tx = grid.x - gx;
	float tz = grid.y - gz;
	int x0 = int(gx);
	int z0 = int(gz);
	int x1 = min(x0 + 1, res);
	int z1 = min(z0 + 1, res);
	float h00 = texelFetch(heightmap, ivec2(x0, z0), 0).r;
	float h10 = texelFetch(heightmap, ivec2(x1, z0), 0).r;
	float h01 = texelFetch(heightmap, ivec2(x0, z1), 0).r;
	float h11 = texelFetch(heightmap, ivec2(x1, z1), 0).r;
	if (tx >= tz) {
		return h00 + tx * (h10 - h00) + tz * (h11 - h10);
	}
	return h00 + tx * (h11 - h01) + tz * (h01 - h00);
}

// Expands the static slot grid from slot_state, snaps it to the terrain heightfield
// and carries phase/row plus world XZ metadata to the fragment shader.
void vertex() {
	int slot = int(VERTEX.z + 0.5);
	vec2 grid = UV;
	ivec2 slot_coord = ivec2(slot, 0);
	vec4 state0 = texelFetch(slot_state, slot_coord, 0);
	bool culled = false;
	if (render_cull_radius > 0.0) {
		vec2 delta = state0.xy - CAMERA_POSITION_WORLD.xz;
		culled = dot(delta, delta) > render_cull_radius * render_cull_radius;
	}
	if (culled) {
		VERTEX = vec3(0.0);
		v_sat_meta = vec2(0.0);
		v_world_xz = vec2(0.0);
	} else {
		vec4 state1 = texelFetch(slot_state, slot_coord + ivec2(0, 1), 0);
		vec2 local = grid * 2.0 - 1.0;
		vec2 world_xz = state0.xy + local.x * state0.zw + local.y * state1.xy;
		float terrain_y = terrain_height(world_xz);
		VERTEX = vec3(world_xz.x, terrain_y + terrain_bias, world_xz.y);
		v_sat_meta = vec2(state1.z, state1.w);
		v_world_xz = world_xz;
	}
}

uniform int rep_mode = 1;
uniform float pixel_range = 8.0;
uniform float softness_texels = 0.0;
uniform int soft_mode = 0;

float msdf_median(float r, float g, float b) {
	return max(min(r, g), min(max(r, g), b));
}

// Reconstructs the SAT shadow coverage for this fragment, discarding samples
// outside the terrain mesh bounds. Outputs: ALBEDO = tint, ALPHA = coverage * opacity.
void fragment() {
	if (v_world_xz.x < terrain_min.x || v_world_xz.y < terrain_min.y
			|| v_world_xz.x > terrain_min.x + terrain_size.x
			|| v_world_xz.y > terrain_min.y + terrain_size.y) {
		discard;
	}
	float phase = fract(v_sat_meta.x + sat_phase_offset);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	float row_raw = v_sat_meta.y;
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
	ALBEDO = tint;
	ALPHA = clamp(coverage * opacity, 0.0, 1.0);
}
