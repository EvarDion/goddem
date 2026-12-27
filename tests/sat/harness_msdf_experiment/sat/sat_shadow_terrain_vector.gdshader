shader_type spatial;
// Terrain-conforming direct-vector SAT experiment: no distance-field atlas;
// vertex() expands each fixed slot grid from slot_state and snaps it onto the
// terrain heightfield, clipping fragments outside the terrain mesh bounds.
// Each fragment loops over the contour segments for its row/frame from RGBAF
// data textures. v_sat_meta.y packs row + tier*256 so per-tier debug tints work.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D cell_map : filter_nearest, repeat_disable;
uniform sampler2D segment_map : filter_nearest, repeat_disable;
uniform sampler2D tier_tints : filter_nearest, repeat_disable;
uniform int segments_w = 1024;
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
	vec4 state1 = texelFetch(slot_state, slot_coord + ivec2(0, 1), 0);
	vec2 local = grid * 2.0 - 1.0;
	vec2 world_xz = state0.xy + local.x * state0.zw + local.y * state1.xy;
	float terrain_y = terrain_height(world_xz);
	VERTEX = vec3(world_xz.x, terrain_y + terrain_bias, world_xz.y);
	v_sat_meta = vec2(state1.z, state1.w);
	v_world_xz = world_xz;
}

uniform float softness_texels = 0.0;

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
