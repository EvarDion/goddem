extends Node3D

## SDF impostor orientation-aware linked-light shading validation.

const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/impostor_orientation"

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _sun: DirectionalLight3D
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
		print("IMPOSTOR_ORIENTATION_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("IMPOSTOR_ORIENTATION_TEST_FAIL %s %s" % [p_label, p_detail])


func _wait_frames(p_count: int) -> void:
	for i in p_count:
		await get_tree().process_frame


func _capture(p_name: String) -> Image:
	await RenderingServer.frame_post_draw
	var image: Image = get_viewport().get_texture().get_image()
	if not p_name.is_empty():
		image.save_png(_out_dir.path_join(p_name))
	return image


func _luma(p_color: Color) -> float:
	return (p_color.r + p_color.g + p_color.b) / 3.0


func _lit_unlit_ratio(p_lit: Image, p_unlit: Image, p_bg: float) -> Dictionary:
	var sum_lit := 0.0
	var sum_unlit := 0.0
	var count := 0
	var width: int = mini(p_lit.get_width(), p_unlit.get_width())
	var height: int = mini(p_lit.get_height(), p_unlit.get_height())
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var unlit := _luma(p_unlit.get_pixel(x, y))
			if absf(unlit - p_bg) < 0.06:
				continue
			sum_unlit += unlit
			sum_lit += _luma(p_lit.get_pixel(x, y))
			count += 1
	var ratio := sum_lit / maxf(sum_unlit, 1e-5)
	return {"ratio": ratio, "pixels": count}


func _capture_pair(p_tag: String) -> Dictionary:
	_mma.set_impostor_lighting_enabled(false)
	await _wait_frames(3)
	var unlit := await _capture("%s_unlit.png" % p_tag)
	_mma.set_impostor_lighting_enabled(true)
	await _wait_frames(3)
	var lit := await _capture("%s_lit.png" % p_tag)
	return {"unlit": unlit, "lit": lit}


func _diff_count(p_a: Image, p_b: Image) -> int:
	var diff := 0
	var width: int = mini(p_a.get_width(), p_b.get_width())
	var height: int = mini(p_a.get_height(), p_b.get_height())
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var ca := p_a.get_pixel(x, y)
			var cb := p_b.get_pixel(x, y)
			if absf(ca.r - cb.r) + absf(ca.g - cb.g) + absf(ca.b - cb.b) > 0.03:
				diff += 1
	return diff


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)

	var bg_color := Color(0.12, 0.12, 0.16)
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = bg_color
	var world_env := WorldEnvironment.new()
	world_env.environment = env
	add_child(world_env)

	_sun = DirectionalLight3D.new()
	_sun.rotation_degrees = Vector3(-35.0, 0.0, 0.0)
	_sun.light_energy = 1.0
	add_child(_sun)

	_camera = Camera3D.new()
	_camera.fov = 45.0
	add_child(_camera)
	_camera.position = Vector3(0.0, 1.5, 4.5)
	_camera.look_at(Vector3(0.0, 1.4, 0.0), Vector3.UP)
	_camera.current = true

	_mma = MultiMeshAnimator3D.new()
	_mma.name = "ImpostorOrientationPopulation"
	add_child(_mma)
	await _wait_frames(2)
	_mma.set("shadow_light", _sun)
	_id = _mma.add_impostor_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), MANIFEST_PATH, 0)
	if _id <= 0:
		push_error("IMPOSTOR_ORIENTATION_TEST_FAIL add_impostor_entity")
		get_tree().quit(1)
		return
	_mma.stop(_id)
	_mma.set_animation_phase(_id, 0.0)
	await _wait_frames(4)

	_expect(is_equal_approx(_mma.get_impostor_light_orientation_strength(), 0.75), "default_orientation_strength", "strength=%.3f" % _mma.get_impostor_light_orientation_strength())
	_mma.set_impostor_light_orientation_strength(1.5)
	_expect(is_equal_approx(_mma.get_impostor_light_orientation_strength(), 1.0), "orientation_strength_clamped")
	_mma.set_impostor_light_orientation_strength(0.75)

	var bg_luma := _luma(bg_color)
	# Yaw 0 faces +Z (toward camera and sun); yaw 180 faces away from sun.
	_mma.set_entity_transform(_id, Transform3D(Basis(Vector3.UP, 0.0), Vector3.ZERO))
	await _wait_frames(4)
	var pair_front: Dictionary = await _capture_pair("orientation_front")
	var front := _lit_unlit_ratio(pair_front["lit"], pair_front["unlit"], bg_luma)
	_expect(int(front["pixels"]) > 100, "front_sprite_visible", "pixels=%d" % int(front["pixels"]))

	_mma.set_entity_transform(_id, Transform3D(Basis(Vector3.UP, PI), Vector3.ZERO))
	await _wait_frames(4)
	var pair_back: Dictionary = await _capture_pair("orientation_back")
	var back := _lit_unlit_ratio(pair_back["lit"], pair_back["unlit"], bg_luma)
	_expect(int(back["pixels"]) > 100, "back_sprite_visible", "pixels=%d" % int(back["pixels"]))
	var front_ratio := float(front["ratio"])
	var back_ratio := float(back["ratio"])
	print("IMPOSTOR_ORIENTATION default front_ratio=%.4f back_ratio=%.4f" % [front_ratio, back_ratio])
	_expect(absf(front_ratio - back_ratio) > 0.01, "character_orientation_changes_lighting", "front=%.4f back=%.4f" % [front_ratio, back_ratio])
	_expect(front_ratio > back_ratio, "front_to_sun_brighter", "front=%.4f back=%.4f" % [front_ratio, back_ratio])

	# Strength 0 preserves the legacy flat-billboard shading (yaw-independent ratio).
	_mma.set_impostor_light_orientation_strength(0.0)
	_mma.set_entity_transform(_id, Transform3D(Basis(Vector3.UP, 0.0), Vector3.ZERO))
	await _wait_frames(4)
	var pair_flat_front: Dictionary = await _capture_pair("orientation_strength0_front")
	var flat_front := _lit_unlit_ratio(pair_flat_front["lit"], pair_flat_front["unlit"], bg_luma)
	_mma.set_entity_transform(_id, Transform3D(Basis(Vector3.UP, PI), Vector3.ZERO))
	await _wait_frames(4)
	var pair_flat_back: Dictionary = await _capture_pair("orientation_strength0_back")
	var flat_back := _lit_unlit_ratio(pair_flat_back["lit"], pair_flat_back["unlit"], bg_luma)
	print("IMPOSTOR_ORIENTATION strength0 front_ratio=%.4f back_ratio=%.4f" % [float(flat_front["ratio"]), float(flat_back["ratio"])])
	_expect(absf(float(flat_front["ratio"]) - float(flat_back["ratio"])) < 0.005, "strength_zero_flat_billboard", "front=%.4f back=%.4f" % [float(flat_front["ratio"]), float(flat_back["ratio"])])

	_mma.set_impostor_light_orientation_strength(0.75)
	_mma.set_entity_transform(_id, Transform3D(Basis(Vector3.UP, 0.0), Vector3.ZERO))
	await _wait_frames(4)
	var pair_oriented: Dictionary = await _capture_pair("orientation_front")
	var oriented_diff := _diff_count(pair_front["lit"], pair_oriented["lit"])
	_expect(oriented_diff < 20, "capture_deterministic_reset", "diff=%d" % oriented_diff)

	# No-light path stays independent of sun rotation.
	_mma.set_impostor_lighting_enabled(false)
	_sun.rotation_degrees = Vector3(-35.0, 120.0, 0.0)
	await _wait_frames(3)
	var dark_a := await _capture("no_light_sun_a.png")
	_sun.rotation_degrees = Vector3(-10.0, -60.0, 0.0)
	await _wait_frames(3)
	var dark_b := await _capture("no_light_sun_b.png")
	_expect(_diff_count(dark_a, dark_b) == 0, "no_light_path_unaffected", "diff=%d" % _diff_count(dark_a, dark_b))

	print("IMPOSTOR_ORIENTATION_TEST done=1 passed=%d failed=%d out=%s" % [_passed, _failed, _out_dir])
	get_tree().quit(1 if _failed > 0 else 0)
