shader_type spatial;
// Goddem Bone VAT attribution control: flat unshaded per-model tint material.
// Used by the built-in flat-parity arm (per-avatar skinned meshes) and the
// plain MultiMesh rendering-floor control. Matches the VAT shader's unshaded
// flat tint output without palette lookup or Compute dispatch.
render_mode unshaded, cull_back;

uniform vec3 albedo : source_color = vec3(0.76, 0.78, 0.82);

void fragment() {
	ALBEDO = albedo;
}
