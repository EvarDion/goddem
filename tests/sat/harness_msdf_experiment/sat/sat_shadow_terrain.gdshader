shader_type spatial;
// Terrain-conforming SAT ground-shadow mesh (harness-side validation mode).
// Each fixed avatar slot is a static grid; vertex() expands it from the
// per-entry slot_state texture and snaps every vertex onto the terrain
// triangle heightfield. Fragments outside the terrain mesh bounds are
// discarded so shadows never paint past the mesh. The atlas is a packed
// BC4/R8 single-channel texture: each logical row is a horizontal strip of
// tight frame cells; rect_map holds the frame-0 cell pixel rect [x,y,w,h] as
// RGBAF. Frame f samples [x + f*w, y, w, h] with a half-texel clamp so
// bilinear filtering never bleeds between adjacent cells.
render_mode unshaded, depth_draw_never, cull_disabled, blend_mix;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform sampler2D rect_map : filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(4096.0, 4096.0);
uniform float sat_frames = 16.0;
uniform float sat_phase_offset = 0.0;
uniform float opacity = 0.9;
// Per-shadow-LOD debug tint: shadow overlay colour (0,0,0 = natural dark
// shadow). The overlay blends the destination toward lod_tint with alpha a:
// black darkens naturally, while a non-black tint paints an obvious coloured
// shadow for LOD banding. Values come from
// Engine.get_sat_shadow_lod_shadow_color(level), which is black while debug
// tinting is disabled.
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
	int row = int(floor(v_sat_meta.y + 0.5));
	vec4 cell_rect = texelFetch(rect_map, ivec2(row, 0), 0);
	vec2 cell = cell_rect.zw;
	vec2 local_px = clamp(UV * cell, vec2(0.5), max(cell - vec2(0.5), vec2(0.5)));
	vec2 uv = (cell_rect.xy + vec2(frame * cell.x, 0.0) + local_px) / atlas_size;
	float a = texture(atlas, uv).r * opacity;
	ALBEDO = lod_tint;
	ALPHA = a;
}
