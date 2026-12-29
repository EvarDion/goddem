extends Node3D

## Renders the 16 baked Walk frames of the standalone SdfImpostor3D at eye
## level and 45-degree camera elevation, plus a short playback check.

const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const FRAMES := 16
const DISTANCE := 6.5
const TARGET := Vector3(0.0, 0.9, 0.0)
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_anim"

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
		push_error("SDF_ANIM_TEST_FAILED class unavailable")
		get_tree().quit(1)
		return
	_impostor.name = "HumanPriestAnimatedImpostor"
	_impostor.set("manifest_path", MANIFEST_PATH)
	add_child(_impostor)
	print("SDF_IMPOSTOR_ANIM_INFO ", _impostor.call("get_impostor_info"))
	if not bool(_impostor.call("is_impostor_valid")):
		push_error("SDF_ANIM_TEST_FAILED %s" % str(_impostor.call("get_validation_error")))
		get_tree().quit(1)
		return
	await get_tree().process_frame
	await RenderingServer.frame_post_draw

	var phase_before: float = float(_impostor.call("get_animation_phase"))
	_impostor.call("play")
	for i in range(12):
		await get_tree().process_frame
	_impostor.call("stop")
	var phase_after: float = float(_impostor.call("get_animation_phase"))
	print("SDF_IMPOSTOR_ANIM_PLAYBACK phase_before=%.4f phase_after=%.4f playing=%s" % [phase_before, phase_after, str(_impostor.call("is_playing"))])

	await _capture_frame_sequence("eye", 0.0)
	await _capture_frame_sequence("down45", 45.0)
	await _capture_palette_variants()
	print("SDF_IMPOSTOR_ANIM_DONE out=%s" % _out_dir)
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


func _capture_frame_sequence(prefix: String, elevation_deg: float) -> void:
	_impostor.call("stop")
	_impostor.call("set_band_override", -1)
	_impostor.call("set_view_override", -1)
	_place_camera(elevation_deg, 0.0)
	for frame in range(FRAMES):
		_impostor.call("set_animation_phase", float(frame) / float(FRAMES))
		await _save_frame("%s_frame%02d.png" % [prefix, frame])


func _capture_palette_variants() -> void:
	_impostor.call("stop")
	_impostor.call("set_band_override", -1)
	_impostor.call("set_view_override", -1)
	_impostor.call("set_animation_phase", 0.25)
	var palette_names: PackedStringArray = _impostor.call("get_palette_names")
	print("SDF_IMPOSTOR_PALETTE names=%s count=%d" % [str(palette_names), int(_impostor.call("get_palette_count"))])
	for elevation in [0.0, 45.0]:
		for palette_id in range(mini(palette_names.size(), 3)):
			_impostor.call("set_palette_id", palette_id)
			_place_camera(elevation, 0.0)
			await _save_frame("palette_%d_%s.png" % [int(elevation), palette_names[palette_id]])
	_impostor.call("set_palette_id", 0)


func _save_frame(file_name: String) -> void:
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(_out_dir.path_join(file_name))
	if error != OK:
		push_error("SDF_ANIM_TEST_FAILED save %s error %d" % [file_name, error])
