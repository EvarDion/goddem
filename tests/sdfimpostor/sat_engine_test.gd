extends Node3D

## Engine SAT shadow renderer validation (MultiMeshAnimator3D + linked light/terrain).

const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const SAT_ATLAS_PATH := "res://sat/single96/human-priest_Walk_sdf.json"
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sat_engine"

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _sun: DirectionalLight3D
var _terrain: MeshInstance3D
var _mma: MultiMeshAnimator3D
var _id := 0
var _failed := 0
var _passed := 0


func _ready() -> void:
	_run.call_deferred()


func _parse_out_dir() -> String:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--out="):
			return arg.trim_prefix("--out=")
	return DEFAULT_OUT_DIR


func _expect(p_condition: bool, p_label: String, p_detail: String = "") -> void:
	if p_condition:
		_passed += 1
		print("SAT_ENGINE_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("SAT_ENGINE_TEST_FAIL %s %s" % [p_label, p_detail])


func _terrain_height(p_x: float, p_z: float) -> float:
	return 0.35 * sin(p_x * 0.6) * cos(p_z * 0.6) + 0.15 * sin((p_x + p_z) * 0.35)


func _build_terrain_mesh() -> ArrayMesh:
	var cells := 24
	var size := 20.0
	var side := cells + 1
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	for iz in side:
		for ix in side:
			var x := -size * 0.5 + size * float(ix) / float(cells)
			var z := -size * 0.5 + size * float(iz) / float(cells)
			vertices.append(Vector3(x, _terrain_height(x, z), z))
			uvs.append(Vector2(float(ix) / float(cells), float(iz) / float(cells)))
	for iz in cells:
		for ix in cells:
			var v00 := iz * side + ix
			var v10 := v00 + 1
			var v01 := v00 + side
			var v11 := v01 + 1
			indices.append(v00)
			indices.append(v01)
			indices.append(v11)
			indices.append(v00)
			indices.append(v11)
			indices.append(v10)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func _wait_frames(p_count: int) -> void:
	for i in p_count:
		await get_tree().process_frame


func _capture(p_name: String) -> Image:
	await RenderingServer.frame_post_draw
	var image: Image = get_viewport().get_texture().get_image()
	image.save_png(_out_dir.path_join(p_name))
	return image


func _diff_count(p_a: Image, p_b: Image) -> int:
	var diff := 0
	var width: int = mini(p_a.get_width(), p_b.get_width())
	var height: int = mini(p_a.get_height(), p_b.get_height())
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var ca := p_a.get_pixel(x, y)
			var cb := p_b.get_pixel(x, y)
			if absf(ca.r - cb.r) + absf(ca.g - cb.g) + absf(ca.b - cb.b) > 0.06:
				diff += 1
	return diff


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)

	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.08, 0.1, 0.14)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.6, 0.65, 0.8)
	env.ambient_light_energy = 0.6
	var world_env := WorldEnvironment.new()
	world_env.environment = env
	add_child(world_env)

	_sun = DirectionalLight3D.new()
	_sun.rotation_degrees = Vector3(-50.0, -30.0, 0.0)
	_sun.light_energy = 1.2
	add_child(_sun)

	_terrain = MeshInstance3D.new()
	_terrain.mesh = _build_terrain_mesh()
	var terrain_material := StandardMaterial3D.new()
	terrain_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	terrain_material.cull_mode = BaseMaterial3D.CULL_DISABLED
	terrain_material.albedo_color = Color(0.55, 0.64, 0.55)
	_terrain.material_override = terrain_material
	add_child(_terrain)

	_camera = Camera3D.new()
	_camera.fov = 50.0
	add_child(_camera)
	_camera.position = Vector3(0.0, 4.5, 6.0)
	_camera.look_at(Vector3(0.0, 0.5, 0.0), Vector3.UP)
	_camera.current = true

	_mma = MultiMeshAnimator3D.new()
	_mma.name = "SatPopulation"
	add_child(_mma)
	await _wait_frames(2)
	_mma.set("shadow_light", _sun)
	_mma.set("terrain_receiver", _terrain)
	await _wait_frames(2)
	_expect(_mma.is_shadow_light_valid(), "linked_light_valid")
	_expect(_mma.is_shadow_terrain_valid(), "linked_terrain_valid")

	# No SAT binding yet.
	var info_before: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(info_before.get("entity_count", -1)) == 0, "no_sat_entities_before_bind", str(info_before))

	_id = _mma.add_impostor_entity(Transform3D(Basis.IDENTITY, Vector3(0.0, _terrain_height(0.0, 0.0), 0.0)), MANIFEST_PATH, 0)
	_expect(_id > 0, "impostor_entity_added")
	_mma.stop(_id)
	_mma.set_animation_phase(_id, 0.0)
	_mma.set_entity_sat_shadow(_id, SAT_ATLAS_PATH)
	await _wait_frames(4)

	_expect(_mma.get_entity_sat_shadow(_id) == SAT_ATLAS_PATH, "sat_binding_roundtrip")
	var info: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(info.get("atlas_count", 0)) == 1, "sat_atlas_loaded", str(info))
	_expect(int(info.get("entity_count", 0)) == 1, "sat_entity_registered")
	_expect(int(info.get("visible_entity_count", 0)) == 1, "sat_entity_visible")
	_expect(bool(info.get("light_valid", false)), "sat_light_state_valid")
	_expect(bool(info.get("terrain_valid", false)), "sat_terrain_state_valid")
	_expect(float(info.get("softness_texels", 0.0)) > 0.0, "sat_softness_positive", "softness=%.3f" % float(info.get("softness_texels", 0.0)))

	await _wait_frames(3)
	var with_sat := await _capture("sat_engine_terrain_phase0.png")
	_mma.set_sat_shadows_enabled(false)
	await _wait_frames(3)
	var without_sat := await _capture("sat_engine_terrain_no_sat.png")
	_mma.set_sat_shadows_enabled(true)
	await _wait_frames(3)
	var sat_diff := _diff_count(with_sat, without_sat)
	_expect(sat_diff > 80, "sat_renders_visible_shadow_pixels", "diff_sampled=%d" % sat_diff)

	# Animation phase must change the shadow (entity is paused, phase is set explicitly).
	_mma.set_animation_phase(_id, 0.5)
	await _wait_frames(3)
	var phase_half := await _capture("sat_engine_terrain_phase50.png")
	var phase_diff := _diff_count(with_sat, phase_half)
	_expect(phase_diff > 100, "sat_animation_phase_changes_shadow", "diff_sampled=%d" % phase_diff)

	# Unlink terrain: flat-mode shadow should also render.
	_mma.set("terrain_receiver", null)
	await _wait_frames(3)
	_expect(not _mma.is_shadow_terrain_valid(), "terrain_unlinked")
	var flat_info: Dictionary = _mma.get_sat_shadow_info()
	_expect(not bool(flat_info.get("terrain_valid", true)), "sat_terrain_state_cleared")
	await _wait_frames(2)
	var flat_with := await _capture("sat_engine_flat_phase50.png")
	_mma.set_sat_shadows_enabled(false)
	await _wait_frames(3)
	var flat_without := await _capture("sat_engine_flat_no_sat.png")
	_mma.set_sat_shadows_enabled(true)
	await _wait_frames(2)
	var flat_diff := _diff_count(flat_with, flat_without)
	_expect(flat_diff > 25, "sat_renders_flat_mode_shadow", "diff_sampled=%d" % flat_diff)

	# Unbind clears atlas/entries.
	_mma.clear_entity_sat_shadow(_id)
	await _wait_frames(2)
	var cleared: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(cleared.get("entity_count", -1)) == 0, "sat_binding_cleared")
	_expect(_mma.get_entity_sat_shadow(_id) == "", "sat_path_cleared")

	# Multiple bound entities grow the MultiMesh capacity and share one atlas.
	var extra_ids: Array[int] = []
	for i in 8:
		var px := -3.5 + float(i % 4) * 2.3
		var pz := -1.5 + float(i / 4) * 3.0
		var eid: int = _mma.add_impostor_entity(Transform3D(Basis.IDENTITY, Vector3(px, _terrain_height(px, pz), pz)), MANIFEST_PATH, 0)
		_mma.set_entity_sat_shadow(eid, SAT_ATLAS_PATH)
		extra_ids.append(eid)
	await _wait_frames(4)
	var multi_info: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(multi_info.get("entity_count", 0)) == 8, "sat_multi_entity_registered", str(multi_info))
	_expect(int(multi_info.get("loaded_atlas_count", 0)) == 1, "sat_multi_shared_atlas")
	_mma.remove_entity(extra_ids[0])
	_mma.remove_entity(extra_ids[1])
	extra_ids.remove_at(0)
	extra_ids.remove_at(0)
	await _wait_frames(3)
	var after_remove: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(after_remove.get("entity_count", 0)) == 6, "sat_multi_entity_removed")
	for eid in extra_ids:
		_mma.clear_entity_sat_shadow(eid)
	await _wait_frames(2)
	var final_info: Dictionary = _mma.get_sat_shadow_info()
	_expect(int(final_info.get("entity_count", -1)) == 0, "sat_multi_cleared")

	print("SAT_ENGINE_TEST done=1 passed=%d failed=%d out=%s" % [_passed, _failed, _out_dir])
	get_tree().quit(1 if _failed > 0 else 0)
