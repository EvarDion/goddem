extends Node3D

## Automatic distance LOD + hysteresis validation for one VAT/impostor entity.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const LOD_DISTANCE := 8.0
const HYSTERESIS := 0.2
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_lod"

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _mma: MultiMeshAnimator3D
var _id := 0


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "LodPopulation"
	add_child(_mma)
	await get_tree().process_frame

	if not _create_entity():
		get_tree().quit(1)
		return
	_mma.set_lod_hysteresis(HYSTERESIS)
	_mma.set_entity_lod_distance(_id, LOD_DISTANCE)
	var failed := 0
	var phase_before: float = _mma.get_entity_animation_phase(_id)
	failed += await _expect("near_start", 4.0, 0, "lod_near_4.png")
	failed += await _expect("near_to_mid_band", 8.0, 0, "")
	failed += await _expect("mid_to_far_switch", 11.0, 5, "lod_far_11.png")
	failed += await _expect("far_to_mid_band", 8.0, 5, "")
	failed += await _expect("mid_to_near_switch", 5.0, 0, "lod_back_near_5.png")
	failed += await _expect("near_to_far_switch_again", 11.0, 5, "lod_far_again_11.png")
	var phase_after: float = _mma.get_entity_animation_phase(_id)
	print("SDF_LOD_TEST_PHASE before=%.4f after=%.4f" % [phase_before, phase_after])
	print("SDF_LOD_TEST_DONE failed=%d out=%s" % [failed, _out_dir])
	get_tree().quit(0 if failed == 0 else 1)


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

	var sun := DirectionalLight3D.new()
	sun.light_energy = 1.1
	sun.rotation_degrees = Vector3(-50.0, -30.0, 0.0)
	add_child(sun)

	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = 30.0
	_camera.near = 0.05
	_camera.far = 150.0
	add_child(_camera)
	_camera.current = true


func _create_entity() -> bool:
	var packed := load(MODEL_PATH) as PackedScene
	if packed == null:
		return false
	var template := packed.instantiate()
	var skeleton := _find_first(template, "Skeleton3D") as Skeleton3D
	var mesh := _find_skinned_mesh(template)
	if skeleton == null or mesh == null:
		template.free()
		return false
	var rig := MultiMeshAnimatorRig.new()
	rig.set_profile_id("human-priest.glb")
	var captured := rig.capture_from_skeleton(skeleton, mesh.get_skin(), "res://bonevat/human-priest_all.bvat.json")
	template.free()
	if not captured or not rig.is_valid():
		push_error("SDF_LOD_TEST_FAILED rig capture: %s" % rig.get_validation_error())
		return false
	_id = _mma.add_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), rig, rig.find_animation(StringName("Walk")))
	if _id <= 0:
		push_error("SDF_LOD_TEST_FAILED add_entity")
		return false
	_mma.stop(_id)
	_mma.set_animation_phase(_id, 0.25)
	_mma.set_entity_impostor_archetype(_id, MANIFEST_PATH, 0)
	return true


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


func _place_camera(distance_m: float) -> void:
	_camera.position = Vector3(0.0, 1.0, distance_m)
	_camera.look_at(Vector3(0.0, 0.85, 0.0), Vector3.UP)


func _expect(label: String, distance_m: float, expected_representation: int, screenshot: String) -> int:
	_place_camera(distance_m)
	for i in range(4):
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var actual: int = _mma.get_entity_representation(_id)
	var camera_distance := _camera.global_position.distance_to(Vector3.ZERO)
	var ok := actual == expected_representation
	print("SDF_LOD_TEST_STEP %s camera_distance=%.3f expected=%d actual=%d ok=%s" % [label, camera_distance, expected_representation, actual, str(ok)])
	if screenshot != "":
		var image := get_viewport().get_texture().get_image()
		var error := image.save_png(_out_dir.path_join(screenshot))
		if error != OK:
			push_error("SDF_LOD_TEST_FAILED save %s error %d" % [screenshot, error])
	return 0 if ok else 1
