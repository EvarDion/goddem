extends Node3D

## SAT shadow coverage/tier darkening and tint validation for SDF impostors.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_shadow"
const PATCH := Rect2i(285, 350, 40, 50)

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _mma: MultiMeshAnimator3D
var _id := 0
var _failed := 0


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	Engine.call("set_sat_shadow_lod_tint_enabled", false)
	Engine.call("set_sat_shadow_opacity", 0.8)
	Engine.call("set_sat_shadow_lod_tints", PackedColorArray([
		Color(0.0, 0.0, 0.0, 1.0),
		Color(1.0, 0.0, 0.0, 1.0),
		Color(0.0, 1.0, 0.0, 1.0),
		Color(0.0, 0.0, 1.0, 1.0),
	]))
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "ShadowPopulation"
	add_child(_mma)
	await get_tree().process_frame
	_id = _mma.add_impostor_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), MANIFEST_PATH, 0)
	if _id <= 0:
		push_error("SDF_SHADOW_TEST_FAILED add_impostor_entity")
		get_tree().quit(1)
		return
	_mma.stop(_id)
	_mma.set_animation_phase(_id, 0.25)
	await _wait_frames(4)

	var baseline: Color = await _capture_and_measure("shadow_00_baseline.png")
	_expect_value("baseline_bright", _luminance(baseline) > 0.45, _color_detail(baseline))

	_mma.set_impostor_shade(0.8)
	await _wait_frames(2)
	var shaded: Color = await _capture_and_measure("shadow_00a_shade_080.png")
	var shade_ratio: float = _luminance(shaded) / maxf(_luminance(baseline), 0.0001)
	_expect_value("shade_080_darkens", shade_ratio > 0.87 and shade_ratio < 0.93, "ratio=%.4f %s" % [shade_ratio, _color_detail(shaded)])
	_expect_value("shade_getter", is_equal_approx(_mma.get_impostor_shade(), 0.8), "shade=%.3f" % _mma.get_impostor_shade())
	_mma.set_impostor_shade(1.0)
	await _wait_frames(2)

	_mma.set_entity_shadow_coverage(_id, 0.5)
	await _wait_frames(2)
	var half: Color = await _capture_and_measure("shadow_01_coverage_050.png")
	_expect_value("half_darkens", _luminance(half) < _luminance(baseline) * 0.95 and _luminance(half) > _luminance(baseline) * 0.55, _color_detail(half))

	_mma.set_entity_shadow_coverage(_id, 1.0)
	await _wait_frames(2)
	var full: Color = await _capture_and_measure("shadow_02_coverage_100.png")
	_expect_value("full_darkens_more", _luminance(full) < _luminance(half) * 0.85 and _luminance(full) > _luminance(baseline) * 0.25, _color_detail(full))

	Engine.call("set_sat_shadow_opacity", 0.5)
	await _wait_frames(2)
	var opacity_half: Color = await _capture_and_measure("shadow_03_opacity_050.png")
	_expect_value("opacity_controls_strength", _luminance(opacity_half) > _luminance(full) * 1.2 and _luminance(opacity_half) < _luminance(baseline) * 0.95, _color_detail(opacity_half))

	Engine.call("set_sat_shadow_opacity", 0.8)
	Engine.call("set_sat_shadow_lod_tint_enabled", true)
	_mma.set_entity_shadow_tier(_id, 2)
	await _wait_frames(2)
	var green: Color = await _capture_and_measure("shadow_04_tint_green_tier2.png")
	_expect_value("tier2_green_tint", green.g > green.r * 1.35 and green.g > green.b * 1.35 and green.g > 0.35, _color_detail(green))

	_mma.set_entity_shadow_tier(_id, 3)
	await _wait_frames(2)
	var blue: Color = await _capture_and_measure("shadow_05_tint_blue_tier3.png")
	_expect_value("tier3_blue_tint", blue.b > blue.r * 1.35 and blue.b > blue.g * 1.35 and blue.b > 0.35, _color_detail(blue))

	_expect_value("mma_getters", is_equal_approx(_mma.get_entity_shadow_coverage(_id), 1.0) and _mma.get_entity_shadow_tier(_id) == 3, "coverage=%.3f tier=%d" % [_mma.get_entity_shadow_coverage(_id), _mma.get_entity_shadow_tier(_id)])

	_mma.set_entity_visible(_id, false)
	var standalone := SdfImpostor3D.new()
	standalone.name = "StandaloneShadow"
	standalone.manifest_path = MANIFEST_PATH
	add_child(standalone)
	await _wait_frames(2)
	standalone.stop()
	standalone.set_animation_phase(0.25)
	standalone.set_shadow_tier(2)
	standalone.set_shadow_coverage(1.0)
	await _wait_frames(2)
	var standalone_green: Color = await _capture_and_measure("shadow_06_standalone_green_tier2.png")
	_expect_value("standalone_green_tint", standalone_green.g > standalone_green.r * 1.35 and standalone_green.g > standalone_green.b * 1.35 and standalone_green.g > 0.35, _color_detail(standalone_green))
	_expect_value("standalone_getters", is_equal_approx(standalone.get_shadow_coverage(), 1.0) and standalone.get_shadow_tier() == 2, "coverage=%.3f tier=%d" % [standalone.get_shadow_coverage(), standalone.get_shadow_tier()])
	standalone.set_impostor_shade(0.8)
	await _wait_frames(2)
	_expect_value("standalone_shade_getter", is_equal_approx(standalone.get_impostor_shade(), 0.8), "shade=%.3f" % standalone.get_impostor_shade())
	standalone.set_impostor_shade(2.0)
	await _wait_frames(1)
	standalone.set_impostor_shade(0.8)
	standalone.set_impostor_shade(1.0)

	print("SDF_SHADOW_TEST_DONE failed=%d out=%s" % [_failed, _out_dir])
	get_tree().quit(0 if _failed == 0 else 1)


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
	_camera.position = Vector3(0.0, 1.0, 4.0)
	_camera.look_at(Vector3(0.0, 0.85, 0.0), Vector3.UP)


func _wait_frames(count: int) -> void:
	for index in range(count):
		await get_tree().process_frame


func _capture_and_measure(filename: String) -> Color:
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(_out_dir.path_join(filename))
	if error != OK:
		push_error("SDF_SHADOW_TEST_FAILED save %s error %d" % [filename, error])
	var total := Color(0.0, 0.0, 0.0, 1.0)
	var count := 0
	for y in range(PATCH.position.y, PATCH.position.y + PATCH.size.y):
		for x in range(PATCH.position.x, PATCH.position.x + PATCH.size.x):
			var pixel := image.get_pixel(x, y)
			total.r += pixel.r
			total.g += pixel.g
			total.b += pixel.b
			count += 1
	total.r /= float(count)
	total.g /= float(count)
	total.b /= float(count)
	print("SDF_SHADOW_AVG %s r=%.4f g=%.4f b=%.4f lum=%.4f" % [filename, total.r, total.g, total.b, _luminance(total)])
	return total


func _luminance(p_color: Color) -> float:
	return (p_color.r + p_color.g + p_color.b) / 3.0


func _color_detail(p_color: Color) -> String:
	return "r=%.4f g=%.4f b=%.4f lum=%.4f" % [p_color.r, p_color.g, p_color.b, _luminance(p_color)]


func _expect_value(label: String, condition: bool, detail: String) -> void:
	if not condition:
		_failed += 1
	print("SDF_SHADOW_CHECK %s ok=%s %s" % [label, str(condition), detail])
