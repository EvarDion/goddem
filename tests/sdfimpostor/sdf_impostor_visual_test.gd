extends Node3D

## Standalone SdfImpostor3D visual validation scene. Renders eye-level and
## 45-degree camera orbits plus a forced-band comparison for review.

const MANIFEST_PATH := "res://sdfimpostor/human_priest/manifest.json"
const VIEWS := 8
const DISTANCE := 6.5
const TARGET := Vector3(0.0, 0.9, 0.0)
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render"

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _impostor: Node3D


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	_impostor = ClassDB.instantiate("SdfImpostor3D")
	if _impostor == null:
		push_error("SDF_IMPOSTOR_TEST_FAILED class unavailable")
		get_tree().quit(1)
		return
	_impostor.name = "HumanPriestImpostor"
	_impostor.set("manifest_path", MANIFEST_PATH)
	add_child(_impostor)
	print("SDF_IMPOSTOR_TEST_INFO ", _impostor.call("get_impostor_info"))
	if not bool(_impostor.call("is_impostor_valid")):
		push_error("SDF_IMPOSTOR_TEST_FAILED %s" % str(_impostor.call("get_validation_error")))
		get_tree().quit(1)
		return

	await get_tree().process_frame
	await RenderingServer.frame_post_draw

	await _capture_orbit("eye", 0.0, -1)
	await _capture_orbit("down45", 45.0, -1)
	await _capture_orbit("eye_forced_down45", 0.0, 1)
	await _capture_override_check()
	print("SDF_IMPOSTOR_TEST_DONE out=%s" % _out_dir)
	get_tree().quit(0)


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
	plane.size = Vector2(40.0, 40.0)
	ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	ground_material.albedo_color = Color(0.12, 0.15, 0.19, 1.0)
	ground.material_override = ground_material
	add_child(ground)

	var axis_marker := MeshInstance3D.new()
	var marker_box := BoxMesh.new()
	marker_box.size = Vector3(0.06, 0.06, 0.06)
	axis_marker.mesh = marker_box
	axis_marker.position = Vector3(0.0, 0.03, 0.0)
	var marker_material := StandardMaterial3D.new()
	marker_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	marker_material.albedo_color = Color(0.9, 0.3, 0.2, 1.0)
	axis_marker.material_override = marker_material
	add_child(axis_marker)

	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = 30.0
	_camera.near = 0.05
	_camera.far = 100.0
	add_child(_camera)
	_camera.current = true


func _place_camera(elevation_deg: float, yaw_deg: float) -> void:
	var elevation := deg_to_rad(elevation_deg)
	var yaw := deg_to_rad(yaw_deg)
	var direction := Vector3(sin(yaw) * cos(elevation), sin(elevation), cos(yaw) * cos(elevation))
	_camera.position = TARGET + direction * DISTANCE
	_camera.look_at(TARGET, Vector3.UP)


func _capture_orbit(prefix: String, elevation_deg: float, band_override: int) -> void:
	_impostor.call("set_band_override", band_override)
	_impostor.call("set_view_override", -1)
	for view_index in range(VIEWS):
		var yaw_deg := 360.0 * float(view_index) / float(VIEWS)
		_place_camera(elevation_deg, yaw_deg)
		await _save_frame("%s_%02d.png" % [prefix, view_index])


func _capture_override_check() -> void:
	_impostor.call("set_band_override", 0)
	_place_camera(0.0, 0.0)
	_impostor.call("set_view_override", 2)
	await _save_frame("override_view2.png")
	_impostor.call("set_view_override", -1)
	_impostor.call("set_band_override", -1)


func _save_frame(file_name: String) -> void:
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(_out_dir.path_join(file_name))
	if error != OK:
		push_error("SDF_IMPOSTOR_TEST_FAILED save %s error %d" % [file_name, error])
