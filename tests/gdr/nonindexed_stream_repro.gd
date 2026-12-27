## Non-indexed terrain regression harness for GDR and shadow passes.
## Runs against the benchmark avatar assets and compares --gdr=enabled with --gdr=disabled.
extends SceneTree

# Non-C# GDR regression repro harness. Runs against animation-bench-webgpu only
# for its avatar GLB assets; it does not modify the benchmark workload or script.
#
# Non-indexed terrain regression (the settlement-demo missing-terrain defect):
#   engine --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus \
#     --rendering-driver vulkan --resolution 1280x720 --disable-vsync --max-fps 0 \
#     --script W:\Work\Godot\goddem\tests\gdr\nonindexed_stream_repro.gd -- \
#     --initial=10 --spawn=1 --spawn_frame=80 --frames=120 --shadows=0 --anim=0 \
#     --nonindexed=1 --gdr=enabled --shot=out.png
# Run once with --gdr=enabled and once with --gdr=disabled and compare the PNGs.
# Before the fix the enabled rebuild showed the non-indexed terrain replaced by
# repeating corrupt triangles; after the fix the two images must match exactly.
#
# Other user args (after bare --):
#   initial=10 spawn=300 spawn_frame=120 frames=220
#   shadows=0 models=4 anim=1
#   aux_visible=0  (keep spawned avatars off-camera so the initial row stays the subject)
#   nonindexed=1   (add six-by-six non-indexed terrain chunks)
#   water=1 merge=1 multimesh=N ...
#   shot=<path>

const MODEL_PATHS := [
	"res://assets/avatars/elf-hunter.glb",
	"res://assets/avatars/dwarf-knight.glb",
	"res://assets/avatars/dwarf-berserker.glb",
	"res://assets/avatars/human-priest.glb",
]

var _initial := 10
var _spawn := 300
var _spawn_frame := 120
var _frames := 220
var _shadows := false
var _spot_lights := 0
var _spot_shadows := false
var _mm_count := 0
var _mm_regrow_frame := 0
var _mm_regrow_count := 0
var _mm_mutate := false
var _water := false
var _merge := false
var _nonindexed_terrain := false
var _water_mat: ShaderMaterial
var _water_node: MeshInstance3D
var _mm: MultiMesh
var _mm_node: MultiMeshInstance3D
var _models := 4
var _anim := true
var _aux_visible := false
var _shot := ""
var _gdr_mode := ""
var _gdr_stage_specs: Array[String] = []
var _gdr_anim_lod_profile := ""
var _gdr_anim_scheduler := ""
var _gdr_anim_lod_buckets := ""
var _gdr_anim_lod_lod0 := ""
var _gdr_anim_lod_budget := ""
var _gdr_anim_lod_diagnostics := ""
var _world: Node3D
var _scenes: Array[PackedScene] = []
var _frame := 0
var _spawned := false
var _saved := false
var _instance_count := 0
var _skeletons := 0
var _skinned_meshes := 0
var _animated_players := 0
var _clips: Array[String] = []
var _camera: Camera3D
var _camera_home := Transform3D()
var _look_away_frame := 0
var _look_back_frame := 0
var _camera_away := false
var _fps_cap := 0
var _camera_zoom := 1.0


## Parses repro options, builds the test scene and configures GDR/shadow settings.
func _initialize() -> void:
	Engine.max_fps = 0
	for arg in OS.get_cmdline_user_args():
		if not arg.begins_with("--") or not arg.contains("="):
			continue
		var pair := arg.substr(2).split("=", true, 1)
		var key := pair[0]
		var value := pair[1]
		match key:
			"initial": _initial = maxi(0, int(value))
			"spawn": _spawn = maxi(0, int(value))
			"spawn_frame": _spawn_frame = maxi(1, int(value))
			"frames": _frames = maxi(_spawn_frame + 2, int(value))
			"shadows": _shadows = value != "0"
			"spot_lights": _spot_lights = maxi(0, int(value))
			"spot_shadows": _spot_shadows = value != "0"
			"multimesh": _mm_count = maxi(0, int(value))
			"mm_regrow_frame": _mm_regrow_frame = maxi(0, int(value))
			"mm_regrow_count": _mm_regrow_count = maxi(0, int(value))
			"mm_mutate": _mm_mutate = value != "0"
			"water": _water = value != "0"
			"merge": _merge = value != "0"
			"nonindexed": _nonindexed_terrain = value != "0"
			"models": _models = clampi(int(value), 1, MODEL_PATHS.size())
			"anim": _anim = value != "0"
			"aux_visible": _aux_visible = value != "0"
			"shot": _shot = value
			"look_away_frame": _look_away_frame = maxi(0, int(value))
			"look_back_frame": _look_back_frame = maxi(0, int(value))
			"fpscap": _fps_cap = maxi(0, int(value))
			"camera_zoom": _camera_zoom = maxf(0.05, float(value))
			"gdr": _gdr_mode = value
			"gdr_stage": _gdr_stage_specs.append(value)
			"gdr_anim_lod_profile": _gdr_anim_lod_profile = value
			"gdr_anim_scheduler": _gdr_anim_scheduler = value
			"gdr_anim_lod_buckets": _gdr_anim_lod_buckets = value
			"gdr_anim_lod_lod0": _gdr_anim_lod_lod0 = value
			"gdr_anim_lod_budget": _gdr_anim_lod_budget = value
			"gdr_anim_lod_diagnostics": _gdr_anim_lod_diagnostics = value
	if _gdr_mode != "" and Engine.has_method("set_gdr_mode"):
		Engine.call("set_gdr_mode", _gdr_mode)
	for spec in _gdr_stage_specs:
		if not spec.contains("="):
			continue
		var parts := spec.split("=", true, 1)
		if Engine.has_method("set_gdr_stage_override"):
			Engine.call("set_gdr_stage_override", parts[0], parts[1])
	if _gdr_anim_lod_profile != "" and Engine.has_method("set_gdr_animation_lod_profile"):
		Engine.call("set_gdr_animation_lod_profile", _gdr_anim_lod_profile)
	if _gdr_anim_scheduler != "" and Engine.has_method("set_gdr_animation_scheduler_mode"):
		Engine.call("set_gdr_animation_scheduler_mode", _gdr_anim_scheduler)
	if _gdr_anim_lod_buckets != "" and Engine.has_method("set_gdr_animation_lod_buckets"):
		Engine.call("set_gdr_animation_lod_buckets", _gdr_anim_lod_buckets)
	if _gdr_anim_lod_lod0 != "" and Engine.has_method("set_gdr_animation_lod0_policy"):
		Engine.call("set_gdr_animation_lod0_policy", _gdr_anim_lod_lod0)
	if _gdr_anim_lod_budget != "" and Engine.has_method("set_gdr_animation_lod_budget_ms"):
		Engine.call("set_gdr_animation_lod_budget_ms", float(_gdr_anim_lod_budget))
	if _gdr_anim_lod_diagnostics != "" and Engine.has_method("set_gdr_animation_lod_diagnostics_enabled"):
		Engine.call("set_gdr_animation_lod_diagnostics_enabled", _gdr_anim_lod_diagnostics != "0")
	Engine.max_fps = _fps_cap
	_world = Node3D.new()
	_world.name = "ReproWorld"
	root.add_child(_world)
	_build_environment()
	for path in MODEL_PATHS:
		var scene := load(path) as PackedScene
		if scene == null:
			push_error("Failed to load avatar: %s" % path)
		_scenes.append(scene)
	_spawn_batch(_initial, 0, Vector3.ZERO)
	_build_multimesh()
	_build_water()
	_build_nonindexed_terrain()
	print("REPRO_READY instances=%d skeletons=%d skinned_meshes=%d gdr=%s atlas=%d" % [
		_instance_count, _skeletons, _skinned_meshes, _gdr_string(), int(ProjectSettings.get_setting("rendering/skinning/skeleton_atlas_mode", 2))
	])


## Creates the camera, sun, sky and ground environment for the repro.
func _build_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.035, 0.05, 0.08)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.55, 0.65, 0.85)
	env.ambient_light_energy = 0.55
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	world_env.environment = env
	_world.add_child(world_env)

	var grid_dim := maxf(18.0, ceilf(sqrt(float(maxi(_initial, 1)))) * 1.8)
	var camera := Camera3D.new()
	camera.fov = 50.0
	_world.add_child(camera)
	camera.look_at_from_position(
		Vector3(0.0, grid_dim * 0.638889 * _camera_zoom, grid_dim * 0.972222 * _camera_zoom),
		Vector3(0.0, 0.8, 0.0),
		Vector3.UP
	)
	camera.current = true
	_camera = camera
	_camera_home = camera.transform

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-50.0, -30.0, 0.0)
	sun.light_energy = 1.3
	sun.shadow_enabled = _shadows
	_world.add_child(sun)

	if _spot_lights > 0:
		for i in _spot_lights:
			var spot := SpotLight3D.new()
			spot.position = Vector3((float(i) - float(_spot_lights - 1) * 0.5) * 3.0, 7.0, 4.0)
			spot.rotation_degrees = Vector3(-75.0, 0.0, 0.0)
			spot.spot_range = 20.0
			spot.spot_angle = 35.0
			spot.light_energy = 2.0
			spot.shadow_enabled = _spot_shadows
			_world.add_child(spot)

	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(80.0, 80.0)
	ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.albedo_color = Color(0.16, 0.18, 0.2)
	ground_material.metallic = 0.1
	ground_material.roughness = 0.85
	ground.material_override = ground_material
	_world.add_child(ground)


## Instances avatars into the scene at the supplied offset.
## @param count Number of avatars to spawn.
## @param start_index First avatar asset index.
## @param offset World-space spawn offset.
func _spawn_batch(count: int, start_index: int, offset: Vector3) -> void:
	var cols := maxi(1, int(ceil(sqrt(float(maxi(_initial, 1))))))
	for i in count:
		var index := start_index + i
		var model_index := 0 if _models == 1 else index % _models
		var scene := _scenes[model_index]
		if scene == null:
			continue
		var avatar := scene.instantiate() as Node3D
		if avatar == null:
			continue
		var col := index % cols
		var row := index / cols
		avatar.position = Vector3(
			(float(col) - float(cols - 1) * 0.5) * 1.8,
			0.0,
			(float(row) - float(cols - 1) * 0.5) * 1.8
		) + offset
		if not _aux_visible and start_index != 0:
			avatar.position += Vector3(0.0, 0.0, -500.0)
		if _merge:
			_merge_rig(avatar)
		_world.add_child(avatar)
		_configure_avatar(avatar, index)
		_instance_count += 1


## Finds the first Skeleton3D below p_node.
## @param p_node Root node to search.
## @return The skeleton, or null when absent.
func _find_skeleton(node: Node) -> Skeleton3D:
	if node is Skeleton3D:
		return node as Skeleton3D
	for child in node.get_children():
		var found := _find_skeleton(child)
		if found != null:
			return found
	return null


## Collects skinned MeshInstance3D nodes below p_node.
## @param p_node Root node to search.
## @param out Receives matching mesh instances.
func _collect_skinned(node: Node, out: Array[MeshInstance3D]) -> void:
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		if mi.mesh != null and mi.skin != null:
			out.append(mi)
	for child in node.get_children():
		_collect_skinned(child, out)


## Computes p_mesh_node's transform relative to p_skeleton.
## @param p_mesh_node Mesh node to convert.
## @param p_skeleton Skeleton reference node.
## @return Transform relative to the skeleton.
func _relative_to_skeleton(mesh_node: Node3D, skeleton: Skeleton3D) -> Transform3D:
	var chain: Array[Transform3D] = []
	var cur: Node = mesh_node
	while cur != skeleton and cur is Node3D:
		chain.append((cur as Node3D).transform)
		cur = cur.get_parent()
	var rel := Transform3D.IDENTITY
	for i in range(chain.size() - 1, -1, -1):
		rel = rel * chain[i]
	return rel


## Merges surface arrays from source meshes into one mesh bound to p_skeleton.
## @param sources Source mesh instances.
## @param p_skeleton Skeleton that drives the merged skin.
## @return Merged surface arrays.
func _merge_surface_arrays(sources: Array, skeleton: Skeleton3D) -> Array:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var uvs := PackedVector2Array()
	var bones := PackedInt32Array()
	var weights := PackedFloat32Array()
	var indices := PackedInt32Array()
	for pair in sources:
		var mi: MeshInstance3D = pair[0]
		var surf: int = pair[1]
		var rel := _relative_to_skeleton(mi, skeleton)
		var nb := rel.basis.inverse().transposed()
		var arrays: Array = mi.mesh.surface_get_arrays(surf)
		var sv: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var sn: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL] if arrays[Mesh.ARRAY_NORMAL] != null else PackedVector3Array()
		var sc: PackedColorArray = arrays[Mesh.ARRAY_COLOR] if arrays[Mesh.ARRAY_COLOR] != null else PackedColorArray()
		var su: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV] if arrays[Mesh.ARRAY_TEX_UV] != null else PackedVector2Array()
		var sb: PackedInt32Array = arrays[Mesh.ARRAY_BONES] if arrays[Mesh.ARRAY_BONES] != null else PackedInt32Array()
		var sw: PackedFloat32Array = arrays[Mesh.ARRAY_WEIGHTS] if arrays[Mesh.ARRAY_WEIGHTS] != null else PackedFloat32Array()
		var si: PackedInt32Array = arrays[Mesh.ARRAY_INDEX] if arrays[Mesh.ARRAY_INDEX] != null else PackedInt32Array()
		var offset := vertices.size()
		for vi in sv.size():
			vertices.append(rel * sv[vi])
			normals.append((nb * sn[vi]).normalized() if vi < sn.size() else Vector3.UP)
			colors.append(sc[vi] if vi < sc.size() else Color.WHITE)
			uvs.append(su[vi] if vi < su.size() else Vector2.ZERO)
		if sb.size() > 0:
			bones.append_array(sb)
		else:
			for k in sv.size() * 4:
				bones.append(0)
		if sw.size() > 0:
			weights.append_array(sw)
		else:
			for k in sv.size() * 4:
				weights.append(0.0)
		if si.size() > 0:
			for idx in si:
				indices.append(offset + idx)
		else:
			for idx in sv.size():
				indices.append(offset + idx)
	var out: Array = []
	out.resize(Mesh.ARRAY_MAX)
	out[Mesh.ARRAY_VERTEX] = vertices
	out[Mesh.ARRAY_NORMAL] = normals
	out[Mesh.ARRAY_COLOR] = colors
	out[Mesh.ARRAY_TEX_UV] = uvs
	out[Mesh.ARRAY_BONES] = bones
	out[Mesh.ARRAY_WEIGHTS] = weights
	out[Mesh.ARRAY_INDEX] = indices
	return out


## Replaces an avatar's skinned meshes with one merged skinned mesh.
## @param avatar Avatar scene node to modify.
func _merge_rig(avatar: Node3D) -> void:
	var skeleton := _find_skeleton(avatar)
	if skeleton == null:
		return
	var meshes: Array[MeshInstance3D] = []
	_collect_skinned(skeleton, meshes)
	if meshes.size() < 2:
		return
	var skin_rid: RID = meshes[0].skin.get_rid()
	for mi in meshes:
		if mi.skin.get_rid() != skin_rid:
			return
	var groups: Dictionary = {}
	var order: Array = []
	for mi in meshes:
		for surf in mi.mesh.get_surface_count():
			var mat: Material = mi.mesh.surface_get_material(surf)
			if mat == null:
				mat = mi.material_override
			var key := mat.get_instance_id() if mat != null else 0
			if not groups.has(key):
				groups[key] = []
				order.append(key)
			groups[key].append([mi, surf])
	if groups.size() >= meshes.size():
		return
	var merged_mesh := ArrayMesh.new()
	for key in order:
		var sources: Array = groups[key]
		var arrays := _merge_surface_arrays(sources, skeleton)
		var before := merged_mesh.get_surface_count()
		merged_mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
		if merged_mesh.get_surface_count() == before:
			return
		var first_mi: MeshInstance3D = sources[0][0]
		var first_surf: int = sources[0][1]
		var mat: Material = first_mi.mesh.surface_get_material(first_surf)
		if mat == null:
			mat = first_mi.material_override
		if mat != null:
			merged_mesh.surface_set_material(merged_mesh.get_surface_count() - 1, mat)
	var merged := MeshInstance3D.new()
	merged.name = "MergedRigMesh"
	merged.mesh = merged_mesh
	merged.skin = meshes[0].skin
	skeleton.add_child(merged)
	merged.skeleton = merged.get_path_to(skeleton)
	for mi in meshes:
		mi.visible = false


## Applies per-instance animation, shadow and material configuration.
## @param avatar Avatar node to configure.
## @param index Avatar index used for deterministic variation.
func _configure_avatar(avatar: Node3D, index: int) -> void:
	var players: Array[AnimationPlayer] = []
	_collect_nodes(avatar, players)
	for player in players:
		var clip_name := _pick_clip(player)
		if clip_name.is_empty():
			continue
		var animation := player.get_animation(clip_name)
		if animation == null:
			continue
		animation.loop_mode = Animation.LOOP_LINEAR
		_clips.append(clip_name)
		player.play(clip_name)
		var phase := 0.0 if not _anim else fposmod(float(index) * 0.137, maxf(animation.length, 0.001))
		player.seek(phase, true)
		if _anim:
			_animated_players += 1
		else:
			player.pause()


## Selects the requested animation clip name from the player.
## @param player AnimationPlayer to inspect.
## @return Clip name to play.
func _pick_clip(player: AnimationPlayer) -> String:
	var names := player.get_animation_list()
	for requested in ["Walk", "Idle", "Run"]:
		for name in names:
			if name == requested:
				return name
	for name in names:
		if name != "RESET":
			return name
	return ""


## Collects AnimationPlayer nodes below p_node.
## @param p_node Root node to search.
## @param players Receives matching players.
func _collect_nodes(node: Node, players: Array[AnimationPlayer]) -> void:
	if node is AnimationPlayer:
		players.append(node)
	elif node is Skeleton3D:
		_skeletons += 1
	elif node is MeshInstance3D:
		var mesh_instance := node as MeshInstance3D
		if mesh_instance.skin != null or str(mesh_instance.skeleton) != "":
			_skinned_meshes += 1
	for child in node.get_children():
		_collect_nodes(child, players)


## Creates the MultiMesh crowd used to exercise indirect/GDR drawing.
func _build_multimesh() -> void:
	if _mm_count <= 0:
		return
	_mm = MultiMesh.new()
	_mm.transform_format = MultiMesh.TRANSFORM_3D
	var box := BoxMesh.new()
	box.size = Vector3(0.25, 0.25, 0.25)
	var mat := StandardMaterial3D.new()
	mat.albedo_color = Color(0.9, 0.25, 0.15)
	mat.roughness = 0.7
	box.material = mat
	_mm.mesh = box
	_mm.instance_count = _mm_count
	_fill_multimesh_transforms(_mm_count)
	_mm_node = MultiMeshInstance3D.new()
	_mm_node.multimesh = _mm
	_world.add_child(_mm_node)


## Fills the MultiMesh instance transforms.
## @param count Number of instances to write.
func _fill_multimesh_transforms(count: int) -> void:
	if _mm == null:
		return
	var cols := maxi(1, int(ceil(sqrt(float(count)))))
	for i in count:
		var col := i % cols
		var row := i / cols
		var pos := Vector3((float(col) - float(cols - 1) * 0.5) * 0.35, 0.15, (float(row) - float(cols - 1) * 0.5) * 0.35 + 2.5)
		_mm.set_instance_transform(i, Transform3D(Basis.IDENTITY, pos))


## Creates the water plane and material.
func _build_water() -> void:
	if not _water:
		return
	var plane := PlaneMesh.new()
	plane.size = Vector2(40.0, 40.0)
	plane.subdivide_width = 96
	plane.subdivide_depth = 96
	var shader := Shader.new()
	shader.code = """
shader_type spatial;
render_mode blend_mix, cull_disabled, depth_draw_never, diffuse_lambert, specular_schlick_ggx, shadows_disabled;
uniform float sim_time = 0.0;
uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;
varying vec3 v_world;
float wave(vec2 pos, float time, vec2 dir, float freq, float amp, float speed) {
	float phase = dot(pos, dir * freq) + time * speed;
	return sin(phase) * amp;
}
void vertex() {
	vec2 wp = VERTEX.xz + MODEL_MATRIX[3].xz;
	v_world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	VERTEX.y += wave(wp, sim_time, vec2(1.0, 0.0), 0.08, 0.35, 0.7) + wave(wp, sim_time, vec2(0.0, 1.0), 0.11, 0.20, 1.1);
}
void fragment() {
	float raw_depth = textureLod(depth_texture, SCREEN_UV, 0.0).r;
	vec4 upos = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_depth, 1.0);
	vec3 scene_view = upos.xyz / upos.w;
	float water_depth = max((-scene_view.z) - (-VERTEX.z), 0.0);
	float depth_alpha = clamp(water_depth * 0.5, 0.15, 1.0);
	float foam = 0.55 + 0.45 * sin(v_world.x * 1.3 + v_world.z * 0.9 + sim_time * 1.8) * sin(v_world.x * 0.7 - v_world.z * 1.6 - sim_time * 1.3);
	ALBEDO = mix(vec3(0.05, 0.35, 0.45), vec3(0.8, 0.9, 0.95), smoothstep(0.25, 0.0, depth_alpha) * foam * 0.5);
	ALPHA = clamp(depth_alpha * 0.88 + foam * 0.12, 0.0, 1.0);
	ROUGHNESS = 0.15;
	METALLIC = 0.0;
}
"""
	_water_mat = ShaderMaterial.new()
	_water_mat.shader = shader
	_water_node = MeshInstance3D.new()
	_water_node.name = "Water"
	_water_node.mesh = plane
	_water_node.material_override = _water_mat
	_water_node.position = Vector3(0.0, 0.06, 0.0)
	_world.add_child(_water_node)


## Returns the procedural terrain height for x,z.
## @param x World X coordinate.
## @param z World Z coordinate.
## @return Terrain height.
func _terrain_height(x: float, z: float) -> float:
	return 0.9 * sin(x * 0.17) + 0.7 * cos(z * 0.13) + 0.35 * sin((x + z) * 0.29)


## Builds the non-indexed terrain mesh that reproduces the missing-terrain defect.
func _build_nonindexed_terrain() -> void:
	if not _nonindexed_terrain:
		return
	var shader := Shader.new()
	shader.code = """
shader_type spatial;
render_mode cull_disabled, specular_schlick_ggx;
uniform float water_level = 1.8;
uniform float detail_strength = 0.22;
uniform float shore_wetness = 0.55;
varying vec3 v_world;
varying vec3 v_normal_world;
varying vec4 v_color;
float hash21(vec2 p) {
	p = fract(p * vec2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return fract(p.x * p.y);
}
float value_noise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
void vertex() {
	v_world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_normal_world = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	v_color = COLOR;
}
void fragment() {
	vec3 col = v_color.rgb;
	float broad = value_noise(v_world.xz * 0.16);
	float fine = value_noise(v_world.xz * 0.95);
	float grain = value_noise(v_world.xz * 5.5);
	float detail = mix(0.84, 1.14, fine) * mix(0.93, 1.07, broad);
	col *= mix(1.0, detail, detail_strength * 2.8);
	col *= mix(1.0, mix(0.82, 1.18, grain), 0.30);
	float slope = 1.0 - clamp(v_normal_world.y, 0.0, 1.0);
	col = mix(col, vec3(0.36, 0.26, 0.17), smoothstep(0.10, 0.35, slope) * 0.35);
	float shore = 1.0 - smoothstep(0.0, 0.65, v_world.y - (water_level - 0.05));
	col = mix(col, col * vec3(0.62, 0.52, 0.42), shore * shore_wetness);
	ALBEDO = col;
	ROUGHNESS = mix(0.95, 0.45, shore * shore_wetness);
	METALLIC = 0.0;
	SPECULAR = 0.35;
}
"""
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("water_level", -12.0)
	var chunks := 6
	var chunk_size := 8.0
	var cells := 8
	var step := chunk_size / float(cells)
	var half := -float(chunks) * chunk_size * 0.5
	for cz in chunks:
		for cx in chunks:
			var ox := half + float(cx) * chunk_size
			var oz := half + float(cz) * chunk_size
			var st := SurfaceTool.new()
			st.begin(Mesh.PRIMITIVE_TRIANGLES)
			for iz in cells:
				for ix in cells:
					var x0 := float(ix) * step
					var x1 := x0 + step
					var z0 := float(iz) * step
					var z1 := z0 + step
					var p00 := Vector3(x0, _terrain_height(ox + x0, oz + z0), z0)
					var p10 := Vector3(x1, _terrain_height(ox + x1, oz + z0), z0)
					var p01 := Vector3(x0, _terrain_height(ox + x0, oz + z1), z1)
					var p11 := Vector3(x1, _terrain_height(ox + x1, oz + z1), z1)
					var c00 := Color(0.20, 0.34, 0.15).lerp(Color(0.34, 0.44, 0.17), clampf((p00.y + 2.0) / 4.5, 0.0, 1.0))
					var c10 := Color(0.20, 0.34, 0.15).lerp(Color(0.34, 0.44, 0.17), clampf((p10.y + 2.0) / 4.5, 0.0, 1.0))
					var c01 := Color(0.20, 0.34, 0.15).lerp(Color(0.34, 0.44, 0.17), clampf((p01.y + 2.0) / 4.5, 0.0, 1.0))
					var c11 := Color(0.20, 0.34, 0.15).lerp(Color(0.34, 0.44, 0.17), clampf((p11.y + 2.0) / 4.5, 0.0, 1.0))
					var n := (p01 - p00).cross(p11 - p00).normalized()
					if n.y < 0.0:
						n = -n
					st.set_normal(n); st.set_color(c00); st.add_vertex(p00)
					st.set_normal(n); st.set_color(c01); st.add_vertex(p01)
					st.set_normal(n); st.set_color(c11); st.add_vertex(p11)
					var n2 := (p11 - p00).cross(p10 - p00).normalized()
					if n2.y < 0.0:
						n2 = -n2
					st.set_normal(n2); st.set_color(c00); st.add_vertex(p00)
					st.set_normal(n2); st.set_color(c11); st.add_vertex(p11)
					st.set_normal(n2); st.set_color(c10); st.add_vertex(p10)
			var mesh := st.commit()
			var mi := MeshInstance3D.new()
			mi.name = "TerrainChunk_%d_%d" % [cx, cz]
			mi.mesh = mesh
			mi.material_override = material
			mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			mi.position = Vector3(ox, 0.02, oz)
			_world.add_child(mi)


## Returns the current GDR status string for reporting.
## @return Human-readable GDR status.
func _gdr_string() -> String:
	if not Engine.has_method("get_gdr_effective_stages"):
		return "n/a"
	var stages: Dictionary = Engine.call("get_gdr_effective_stages")
	var mode := str(stages.get("mode", "n/a"))
	var enabled: Array[String] = []
	for key in ["gpu_culling", "gpu_occlusion", "gpu_lod", "gpu_instance_prep", "gpu_indirect_draw", "gpu_animation", "gpu_skinning", "gpu_spatial_processing", "gpu_command_bins", "gpu_animation_lod", "gpu_render_list"]:
		var info: Variant = stages.get(key, {})
		if info is Dictionary and bool((info as Dictionary).get("enabled", false)):
			enabled.append(key)
	var profile := ""
	if Engine.has_method("get_gdr_animation_lod_profile"):
		profile = str(Engine.call("get_gdr_animation_lod_profile"))
	return "%s:%s[%s]" % [mode, ",".join(enabled), profile]


## Prints animation LOD diagnostics under a tag.
## @param tag Label printed before the counters.
func _print_anim_lod_stats(tag: String) -> void:
	if not Engine.has_method("get_gdr_animation_lod_stats"):
		return
	var s: Dictionary = Engine.call("get_gdr_animation_lod_stats")
	var phase_entries := PackedStringArray()
	for p in range(16):
		var pe := int(s.get("eval_phase_%d" % p, 0))
		var ps := int(s.get("skip_phase_%d" % p, 0))
		if pe + ps > 0:
			phase_entries.append("%d:%d/%d" % [p, pe, ps])
	var phases := ",".join(phase_entries)
	var levels := ""
	for i in 6:
		levels += " l%d=%d/%d" % [i, int(s.get("eval_lod_%d" % i, 0)), int(s.get("skip_lod_%d" % i, 0))]
	print("REPRO_ANIM_LOD_STATS frame=%d ms=%d fps=%.1f tag=%s checks=%d evaluated=%d skipped=%d fallback=%d/%d/%d offscreen_evaluated=%d offscreen_skipped=%d dueInt=%d dueFull=%d dueTime=%d meshLod=%d/%d/%d/%d%s sched=%s buckets=%s cur=%d avgMs=%.3f lastMs=%.3f ctrl=%s up=%d down=%d bskip=%d iskip=%d forced=%d overdue=%d m4last=%d m4peak=%d m4tasks=%d phases=%s" % [
		_frame, Time.get_ticks_msec(), Engine.get_frames_per_second(), tag, int(s.get("checks", 0)), int(s.get("evaluated", 0)), int(s.get("skipped", 0)),
		int(s.get("fallback_ineligible", 0)), int(s.get("fallback_not_ready", 0)), int(s.get("fallback_binding", 0)),
		int(s.get("offscreen_evaluated", 0)), int(s.get("offscreen_skipped", 0)),
		int(s.get("due_interval", 0)), int(s.get("due_full_rate", 0)), int(s.get("due_time", 0)),
		int(s.get("mesh_lod_vis_0", 0)), int(s.get("mesh_lod_vis_1", 0)), int(s.get("mesh_lod_vis_2", 0)), int(s.get("mesh_lod_vis_3", 0)), levels,
		str(s.get("scheduler_mode", "n/a")), str(s.get("bucket_request", "n/a")), int(s.get("bucket_count", 0)),
		float(s.get("animation_cost_avg_ms", 0.0)), float(s.get("animation_cost_last_ms", 0.0)), str(s.get("controller_state", "n/a")),
		int(s.get("controller_transitions_up", 0)), int(s.get("controller_transitions_down", 0)),
		int(s.get("bucket_skips", 0)), int(s.get("interval_skips", 0)), int(s.get("forced_updates", 0)), int(s.get("overdue_updates", 0)),
		int(s.get("m4_skinning_dispatches_last", 0)), int(s.get("m4_skinning_dispatches_peak", 0)), int(s.get("m4_skinning_tasks_last", 0)),
		phases
	])


## Advances the camera sweep used to exercise animation LOD.
func _update_animation_lod_camera() -> void:
	if _camera == null:
		return
	if _look_away_frame > 0 and _frame == _look_away_frame:
		_camera_away = true
		# Look away from the avatars but keep ground in view so the GDR
		# GPU-culling scene stays active and off-screen animation throttling is
		# tested without disabling the GPU animation stage.
		_camera.look_at_from_position(Vector3(0.0, 3.0, 25.0), Vector3(0.0, 0.0, 35.0), Vector3.UP)
		print("REPRO_CAMERA_AWAY frame=%d" % _frame)
		_print_anim_lod_stats("look_away")
	elif _look_back_frame > 0 and _frame == _look_back_frame:
		_camera_away = false
		_camera.transform = _camera_home
		print("REPRO_CAMERA_BACK frame=%d" % _frame)
		_print_anim_lod_stats("look_back")


## Advances the repro simulation and handles screenshot/quit timing.
## @param _delta Frame delta.
## @return true when the repro is finished.
func _process(_delta: float) -> bool:
	_frame += 1
	_update_animation_lod_camera()
	if _frame == _spawn_frame and not _spawned:
		_spawned = true
		print("REPRO_SPAWN_BEGIN frame=%d spawn=%d" % [_frame, _spawn])
		_spawn_batch(_spawn, _initial, Vector3.ZERO)
		print("REPRO_SPAWN_DONE frame=%d instances=%d skeletons=%d skinned_meshes=%d gdr=%s" % [
			_frame, _instance_count, _skeletons, _skinned_meshes, _gdr_string()
		])
	if _shot != "" and not _saved and _frame >= _frames:
		_saved = true
		var image := root.get_texture().get_image()
		if image != null:
			var err := image.save_png(_shot)
			print("REPRO_SHOT path=%s size=%dx%d err=%d" % [_shot, image.get_width(), image.get_height(), err])
		else:
			print("REPRO_SHOT path=%s error=null" % _shot)
	if _mm != null and _mm_regrow_frame > 0 and _frame == _mm_regrow_frame and _mm_regrow_count > _mm.instance_count:
		_mm_regrow_frame = 0
		print("REPRO_MM_REGROW old=%d new=%d" % [_mm.instance_count, _mm_regrow_count])
		_mm.instance_count = _mm_regrow_count
		_fill_multimesh_transforms(_mm_regrow_count)
	if _mm != null and _mm_mutate and _mm.instance_count > 0:
		var shift := Vector3(sin(float(_frame) * 0.07) * 0.4, 0.0, 0.0)
		for i in _mm.instance_count:
			var col := i % maxi(1, int(ceil(sqrt(float(_mm.instance_count)))))
			var row := i / maxi(1, int(ceil(sqrt(float(_mm.instance_count)))))
			var cols := maxi(1, int(ceil(sqrt(float(_mm.instance_count)))))
			var pos := Vector3((float(col) - float(cols - 1) * 0.5) * 0.35, 0.15, (float(row) - float(cols - 1) * 0.5) * 0.35 + 2.5) + shift
			_mm.set_instance_transform(i, Transform3D(Basis.IDENTITY, pos))
	if _water_mat != null:
		_water_mat.set_shader_parameter("sim_time", float(_frame) * 0.016)
	if _frame >= _frames + 2:
		_print_anim_lod_stats("final")
		print("REPRO_DONE frame=%d instances=%d skeletons=%d skinned_meshes=%d animated=%d gdr=%s" % [
			_frame, _instance_count, _skeletons, _skinned_meshes, _animated_players, _gdr_string()
		])
		quit()
	return false
