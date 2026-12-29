extends Node3D

## First MultiMeshAnimator3D SDF impostor integration test: 64 batched
## impostor entities from one shared manifest, no per-entity scene nodes.

const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const GRID := 8
const SPACING := 2.6
const DISTANCE := 21.0
const TARGET := Vector3(1.5, 1.1, 0.0)
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_pop"

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _mma: MultiMeshAnimator3D
var _ids: PackedInt64Array = PackedInt64Array()


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	_mma = ClassDB.instantiate("MultiMeshAnimator3D")
	if _mma == null:
		push_error("SDF_POP_TEST_FAILED MultiMeshAnimator3D unavailable")
		get_tree().quit(1)
		return
	_mma.name = "ImpostorPopulation"
	_mma.set_spatial_shard_cell_size(16.0)
	add_child(_mma)
	await get_tree().process_frame

	var half := (GRID - 1) * 0.5
	for i in range(GRID * GRID):
		var x := (float(i % GRID) - half) * SPACING
		var z := (float(i / GRID) - half) * SPACING
		var yaw := deg_to_rad(float((i * 37) % 360))
		var transform := Transform3D(Basis(Vector3.UP, yaw), Vector3(x, 0.0, z))
		var id: int = _mma.call("add_impostor_entity", transform, MANIFEST_PATH, 0)
		if id <= 0:
			push_error("SDF_POP_TEST_FAILED add_impostor_entity at %d" % i)
			get_tree().quit(1)
			return
		_ids.append(id)
		_mma.call("stop", id)
		_mma.call("set_animation_phase", id, float(i % 16) / 16.0)
		_mma.call("set_entity_palette", id, i % 3)

	var switch_id := _add_representation_switch_entity()
	var stats_before: Dictionary = _mma.call("get_population_statistics")
	print("SDF_POP_TEST_STATS_BEFORE ", stats_before)
	var expected_count := GRID * GRID + (1 if switch_id > 0 else 0)
	if int(stats_before.get("entity_count", 0)) != expected_count:
		push_error("SDF_POP_TEST_FAILED entity count mismatch expected=%d got=%d" % [expected_count, int(stats_before.get("entity_count", 0))])
		get_tree().quit(1)
		return
	var impostor_stats: Dictionary = stats_before.get("impostor", {})
	print("SDF_POP_TEST_SHARDS count=%d populated=%d cell_size=%.1f" % [int(impostor_stats.get("shard_count", 0)), int(impostor_stats.get("populated_shard_count", 0)), float(impostor_stats.get("spatial_shard_cell_size", 0.0))])
	if int(impostor_stats.get("shard_count", 0)) < 2 or absf(float(impostor_stats.get("spatial_shard_cell_size", 0.0)) - 16.0) > 0.01:
		push_error("SDF_POP_TEST_FAILED spatial shard setup expected multiple shards at 16 m cells")
		get_tree().quit(1)
		return

	_mma.call("set_entity_visible", _ids[0], false)
	var stats_hidden: Dictionary = _mma.call("get_population_statistics")
	print("SDF_POP_TEST_STATS_HIDDEN active=", stats_hidden.get("impostor", {}).get("active_entity_count"))
	_mma.call("set_entity_visible", _ids[0], true)

	var flat := PackedFloat32Array()
	flat.resize(_ids.size() * 12)
	for i in range(_ids.size()):
		var x := (float(i % GRID) - half) * SPACING + 1.5
		var z := (float(i / GRID) - half) * SPACING
		var yaw := deg_to_rad(float((i * 37) % 360))
		var t := Transform3D(Basis(Vector3.UP, yaw), Vector3(x, 0.0, z))
		var offset := i * 12
		flat[offset + 0] = t.basis.x.x
		flat[offset + 1] = t.basis.y.x
		flat[offset + 2] = t.basis.z.x
		flat[offset + 3] = t.origin.x
		flat[offset + 4] = t.basis.x.y
		flat[offset + 5] = t.basis.y.y
		flat[offset + 6] = t.basis.z.y
		flat[offset + 7] = t.origin.y
		flat[offset + 8] = t.basis.x.z
		flat[offset + 9] = t.basis.y.z
		flat[offset + 10] = t.basis.z.z
		flat[offset + 11] = t.origin.z
	var applied: int = _mma.call("set_entity_transforms", _ids, flat)
	print("SDF_POP_TEST_BULK applied=", applied)
	await get_tree().process_frame
	var stats_after_bulk: Dictionary = _mma.call("get_population_statistics")
	var impostor_after: Dictionary = stats_after_bulk.get("impostor", {})
	print("SDF_POP_TEST_SHARDS_AFTER_BULK count=%d populated=%d active=%d" % [int(impostor_after.get("shard_count", 0)), int(impostor_after.get("populated_shard_count", 0)), int(impostor_after.get("active_entity_count", 0))])
	if int(impostor_after.get("active_entity_count", 0)) != expected_count:
		push_error("SDF_POP_TEST_FAILED active entity count after bulk update")
		get_tree().quit(1)
		return

	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	for elevation in [0.0, 45.0]:
		for yaw in [0.0, 45.0, 90.0, 135.0]:
			_place_camera(elevation, yaw)
			await _save_frame("pop_%d_%03d.png" % [int(elevation), int(yaw)])
	await _test_cache_eviction(switch_id)
	print("SDF_POP_TEST_DONE out=%s" % _out_dir)
	get_tree().quit(0)


func _test_cache_eviction(switch_id: int) -> void:
	for id in _ids:
		_mma.call("remove_entity", id)
	if switch_id > 0:
		_mma.call("remove_entity", switch_id)
	await get_tree().process_frame
	var stats_unloaded: Dictionary = _mma.call("get_population_statistics")
	var impostor_unloaded: Dictionary = stats_unloaded.get("impostor", {})
	print("SDF_POP_TEST_EVICT entity_count=%d loaded_archetypes=%d shards=%d atlas_textures=%d" % [int(stats_unloaded.get("entity_count", 0)), int(impostor_unloaded.get("loaded_archetype_count", 0)), int(impostor_unloaded.get("shard_count", 0)), int(impostor_unloaded.get("atlas_texture_count", 0))])
	var evicted_ok := int(stats_unloaded.get("entity_count", 0)) == 0 and int(impostor_unloaded.get("loaded_archetype_count", 0)) == 0 and int(impostor_unloaded.get("shard_count", 0)) == 0 and int(impostor_unloaded.get("atlas_texture_count", 0)) == 0
	var reload_id: int = _mma.call("add_impostor_entity", Transform3D(Basis.IDENTITY, Vector3(0, 0, 0)), MANIFEST_PATH, 0)
	await get_tree().process_frame
	var stats_reloaded: Dictionary = _mma.call("get_population_statistics")
	var impostor_reloaded: Dictionary = stats_reloaded.get("impostor", {})
	print("SDF_POP_TEST_RELOAD id=%d loaded_archetypes=%d active=%d atlas_textures=%d" % [reload_id, int(impostor_reloaded.get("loaded_archetype_count", 0)), int(impostor_reloaded.get("active_entity_count", 0)), int(impostor_reloaded.get("atlas_texture_count", 0))])
	var reload_ok := reload_id > 0 and int(impostor_reloaded.get("loaded_archetype_count", 0)) == 1 and int(impostor_reloaded.get("active_entity_count", 0)) == 1 and int(impostor_reloaded.get("atlas_texture_count", 0)) == 4
	print("SDF_POP_TEST_CACHE evicted_ok=%s reload_ok=%s" % [str(evicted_ok), str(reload_ok)])
	if not evicted_ok or not reload_ok:
		push_error("SDF_POP_TEST_FAILED cache eviction/reload validation")
	if reload_id > 0:
		_mma.call("remove_entity", reload_id)


func _add_representation_switch_entity() -> int:
	var packed := load(MODEL_PATH) as PackedScene
	if packed == null:
		return 0
	var template := packed.instantiate()
	var skeleton := _find_first(template, "Skeleton3D") as Skeleton3D
	var mesh := _find_skinned_mesh(template)
	if skeleton == null or mesh == null:
		template.free()
		return 0
	var rig := MultiMeshAnimatorRig.new()
	rig.set_profile_id("human-priest.glb")
	var captured := rig.capture_from_skeleton(skeleton, mesh.get_skin(), "res://bonevat/human-priest_all.bvat.json")
	template.free()
	if not captured or not rig.is_valid():
		print("SDF_POP_TEST_SWITCH rig capture failed: ", rig.get_validation_error())
		return 0
	var walk := rig.find_animation(StringName("Walk"))
	var transform := Transform3D(Basis.IDENTITY, Vector3(-7.5, 0.0, 7.5))
	var id: int = _mma.call("add_entity", transform, rig, walk)
	if id <= 0:
		print("SDF_POP_TEST_SWITCH add_entity failed")
		return 0
	_mma.call("set_entity_impostor_archetype", id, MANIFEST_PATH, 0)
	_mma.call("stop", id)
	_mma.call("set_animation_phase", id, 0.25)
	_mma.call("set_entity_representation", id, 5)
	var rep_impostor: int = _mma.call("get_entity_representation", id)
	_mma.call("set_entity_palette", id, 1)
	_mma.call("set_entity_representation", id, 0)
	var rep_vat: int = _mma.call("get_entity_representation", id)
	_mma.call("set_entity_representation", id, 5)
	var rep_impostor_again: int = _mma.call("get_entity_representation", id)
	_mma.call("set_entity_palette", id, 1)
	print("SDF_POP_TEST_SWITCH id=%d impostor=%d vat=%d impostor_again=%d" % [id, rep_impostor, rep_vat, rep_impostor_again])
	if rep_impostor != 5 or rep_vat != 0 or rep_impostor_again != 5:
		return 0
	return id


func _find_first(node: Node, type_name: String) -> Node:
	if node.is_class(type_name):
		return node
	for child in node.get_children():
		var found := _find_first(child, type_name)
		if found != null:
			return found
	return null


func _find_skinned_mesh(node: Node) -> MeshInstance3D:
	if node is MeshInstance3D:
		var mesh := node as MeshInstance3D
		if mesh.get_skin() != null:
			return mesh
	for child in node.get_children():
		var found := _find_skinned_mesh(child)
		if found != null:
			return found
	return null


func _parse_out_dir() -> String:
	for argument in OS.get_cmdline_user_args():
		if argument.begins_with("--out="):
			return argument.trim_prefix("--out=")
	return DEFAULT_OUT_DIR


func _setup_scene() -> void:
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.065, 0.08, 0.11, 1.0)
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.55, 0.6, 0.7, 1.0)
	environment.ambient_light_energy = 0.5
	var world_environment := WorldEnvironment.new()
	world_environment.environment = environment
	add_child(world_environment)

	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(80.0, 80.0)
	ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	ground_material.albedo_color = Color(0.12, 0.15, 0.19, 1.0)
	ground.material_override = ground_material
	add_child(ground)

	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = 35.0
	_camera.near = 0.05
	_camera.far = 150.0
	add_child(_camera)
	_camera.current = true


func _place_camera(elevation_deg: float, yaw_deg: float) -> void:
	var elevation := deg_to_rad(elevation_deg)
	var yaw := deg_to_rad(yaw_deg)
	var direction := Vector3(sin(yaw) * cos(elevation), sin(elevation), cos(yaw) * cos(elevation))
	_camera.position = TARGET + direction * DISTANCE
	_camera.look_at(TARGET, Vector3.UP)


func _save_frame(file_name: String) -> void:
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(_out_dir.path_join(file_name))
	if error != OK:
		push_error("SDF_POP_TEST_FAILED save %s error %d" % [file_name, error])
