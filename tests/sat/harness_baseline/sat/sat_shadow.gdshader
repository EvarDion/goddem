shader_type spatial;
// Prototype SAT ground-shadow mesh (harness-side experiment).
// Quads are baked into an ArrayMesh (one per model/LOD entry); per-quad tile
// selection rides on UV2 = (phase, row).  The atlas is a packed BC4/R8
// single-channel texture: each logical row is a horizontal strip of tight
// frame cells; rect_map holds the frame-0 cell pixel rect [x, y, w, h] as
// RGBAF.  Frame f samples [x + f * w, y, w, h] with a half-texel clamp so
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

// Computes the shadow overlay for this fragment by sampling the baked atlas
// cell for the current animation phase and logical row.
// Inputs: UV (normalized in-cell coordinates), UV2 (phase, row), atlas and
// rect_map textures plus the phase/opacity/tint uniforms.
// Outputs: ALBEDO = lod_tint, ALPHA = atlas coverage * opacity.
void fragment() {
	float phase = fract(UV2.x + sat_phase_offset);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	int row = int(floor(UV2.y + 0.5));
	vec4 cell_rect = texelFetch(rect_map, ivec2(row, 0), 0);
	vec2 cell = cell_rect.zw;
	vec2 local_px = clamp(UV * cell, vec2(0.5), max(cell - vec2(0.5), vec2(0.5)));
	vec2 uv = (cell_rect.xy + vec2(frame * cell.x, 0.0) + local_px) / atlas_size;
	float a = texture(atlas, uv).r * opacity;
	ALBEDO = lod_tint;
	ALPHA = a;
}
