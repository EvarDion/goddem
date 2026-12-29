extends Node3D

## Physical solar SAT penumbra validation (MultiMeshAnimator3D + linked light).

const SAT_ATLAS_PATH := "res://sat/single96/human-priest_Walk_sdf.json"
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sat_penumbra"
const SUN_ANGULAR_DIAMETER := 0.0093

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _sun: DirectionalLight3D
var _mma: MultiMeshAnimator3D
var _id := 0
var _rig: MultiMeshAnimatorRig
var _failed := 0
var _passed := 0
var _background: Image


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
		print("SAT_PENUMBRA_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("SAT_PENUMBRA_TEST_FAIL %s %s" % [p_label, p_detail])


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


func _shadow_stats(p_with: Image, p_without: Image) -> Dictionary:
	# Shadow darkens the uniform background; soft edge pixels are partially
	# darkened relative to the fully covered shadow plateau.
	var width: int = mini(p_with.get_width(), p_without.get_width())
	var height: int = mini(p_with.get_height(), p_without.get_height())
	var max_diff := 0.0
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var diff := _luma(p_without.get_pixel(x, y)) - _luma(p_with.get_pixel(x, y))
			max_diff = maxf(max_diff, diff)
	var shadow_count := 0
	var soft_count := 0
	var soft_lo := max_diff * 0.15
	var soft_hi := max_diff * 0.85
	var cutoff := maxf(max_diff * 0.05, 0.01)
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var diff := _luma(p_without.get_pixel(x, y)) - _luma(p_with.get_pixel(x, y))
			if diff < cutoff:
				continue
			shadow_count += 1
			if diff > soft_lo and diff < soft_hi:
				soft_count += 1
	return {"shadow": shadow_count, "soft": soft_count, "max_diff": max_diff}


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


func _set_sun_elevation_degrees(p_elevation: float) -> void:
	_sun.rotation_degrees = Vector3(-p_elevation, 0.0, 0.0)


func _set_sun_angles(p_elevation: float, p_azimuth: float) -> void:
	_sun.rotation_degrees = Vector3(-p_elevation, p_azimuth, 0.0)


func _shadow_centroid(p_with: Image, p_without: Image) -> Dictionary:
	var sum_weight := 0.0
	var sum_x := 0.0
	var sum_y := 0.0
	var count := 0
	var width: int = p_with.get_width()
	var height: int = p_with.get_height()
	for y in range(0, height, 2):
		for x in range(0, width, 2):
			var diff := _luma(p_without.get_pixel(x, y)) - _luma(p_with.get_pixel(x, y))
			if diff < 0.015:
				continue
			count += 1
			sum_weight += diff
			sum_x += float(x) * diff
			sum_y += float(y) * diff
	if sum_weight <= 1e-6:
		return {"centroid": Vector2.ZERO, "weight": 0.0, "count": 0}
	return {"centroid": Vector2(sum_x / sum_weight, sum_y / sum_weight), "weight": sum_weight, "count": count}


func _build_population() -> void:
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "SatPenumbraPopulation"
	add_child(_mma)
	await _wait_frames(2)
	_mma.set("shadow_light", _sun)
	await _wait_frames(2)
	var rig := MultiMeshAnimatorRig.new()
	rig.set_profile_id("sat_penumbra_probe")
	_rig = rig
	_id = _mma.add_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), rig, -1)
	if _id <= 0:
		push_error("SAT_PENUMBRA_TEST_FAIL add_entity id=%d" % _id)
		return
	_mma.set_entity_visible(_id, true)
	_mma.set_entity_sat_shadow(_id, SAT_ATLAS_PATH)
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_PHYSICAL)
	await _wait_frames(4)


func _run_math_checks() -> void:
	_expect(_mma.get_sat_penumbra_mode() == MultiMeshAnimator3D.SAT_PENUMBRA_PHYSICAL, "default_penumbra_mode_physical")
	_expect(not _mma.is_sat_penumbra_height_gradient_enabled(), "default_height_gradient_disabled")
	_expect(is_equal_approx(_mma.get_sat_sun_angular_diameter(), SUN_ANGULAR_DIAMETER), "default_sun_angular_diameter")
	_expect(is_equal_approx(_mma.get_sat_penumbra_caster_height(), 1.8), "default_caster_height")
	_expect(is_equal_approx(_mma.get_sat_max_penumbra_world_width(), 2.0), "default_max_penumbra_width")
	_expect(is_equal_approx(_mma.get_sat_min_elevation_squared(), 0.0019), "default_min_elevation_squared")
	_expect(is_equal_approx(_mma.get_sat_low_sun_opacity_scale(), 0.35), "default_low_sun_opacity_scale")
	_expect(is_equal_approx(_mma.get_sat_high_sun_opacity_scale(), 1.0), "default_high_sun_opacity_scale")
	_mma.set_sat_low_sun_opacity_scale(0.2)
	_mma.set_sat_high_sun_opacity_scale(0.9)
	_expect(is_equal_approx(_mma.get_sat_low_sun_opacity_scale(), 0.2) and is_equal_approx(_mma.get_sat_high_sun_opacity_scale(), 0.9), "opacity_scale_roundtrip")
	_mma.set_sat_low_sun_opacity_scale(0.35)
	_mma.set_sat_high_sun_opacity_scale(1.0)

	var elevations := [90.0, 60.0, 45.0, 30.0, 20.0, 15.0, 10.0]
	var scales: Array[float] = []
	for elev in elevations:
		_set_sun_elevation_degrees(elev)
		await _wait_frames(3)
		var info: Dictionary = _mma.get_shadow_light_info()
		var sin_elev := sin(deg_to_rad(elev))
		var expected_sq := maxf(sin_elev * sin_elev, float(info.get("min_elevation_squared", 0.0019)))
		var expected_scale := SUN_ANGULAR_DIAMETER / expected_sq
		var expected_width := minf(1.8 * expected_scale, 2.0)
		var expected_opacity_scale := 0.35 if elev <= 10.0 else (1.0 if elev >= 65.0 else lerpf(0.35, 1.0, smoothstep(10.0, 65.0, elev)))
		_expect(absf(float(info.get("opacity_scale", 0.0)) - expected_opacity_scale) < 0.002, "opacity_scale_%d" % int(elev), "got=%.4f want=%.4f" % [float(info.get("opacity_scale", 0.0)), expected_opacity_scale])
		_expect(absf(_mma.get_shadow_opacity_scale() - expected_opacity_scale) < 0.002, "getter_opacity_scale_%d" % int(elev))
		_expect(absf(float(info.get("elevation_sine", -1.0)) - sin_elev) < 0.002, "sin_%d" % int(elev), "got=%.6f want=%.6f" % [float(info.get("elevation_sine", -1.0)), sin_elev])
		_expect(absf(float(info.get("solar_softness_scale", 0.0)) - expected_scale) < expected_scale * 0.002, "scale_%d" % int(elev), "got=%.5f want=%.5f" % [float(info.get("solar_softness_scale", 0.0)), expected_scale])
		_expect(absf(float(info.get("penumbra_world_width", 0.0)) - expected_width) < expected_width * 0.002 + 0.0001, "width_%d" % int(elev), "got=%.5f want=%.5f" % [float(info.get("penumbra_world_width", 0.0)), expected_width])
		_expect(absf(_mma.get_shadow_penumbra_world_width() - expected_width) < expected_width * 0.002 + 0.0001, "getter_width_%d" % int(elev))
		scales.append(expected_scale)
	for i in range(1, scales.size()):
		_expect(scales[i] > scales[i - 1], "scale_monotonic_%d" % int(elevations[i]), "%.5f > %.5f" % [scales[i], scales[i - 1]])
	_expect(scales[6] / scales[3] > 5.0, "low_sun_nonlinear", "ratio=%.2f" % (scales[6] / scales[3]))

	# Maximum penumbra world width clamp.
	_mma.set_sat_max_penumbra_world_width(0.05)
	_set_sun_elevation_degrees(20.0)
	await _wait_frames(3)
	_expect(absf(_mma.get_shadow_penumbra_world_width() - 0.05) < 0.0005, "max_width_clamp", "width=%.5f" % _mma.get_shadow_penumbra_world_width())
	_mma.set_sat_max_penumbra_world_width(2.0)

	# Minimum elevation squared clamp (10 deg sin^2 ~= 0.0302 < 0.1).
	_mma.set_sat_min_elevation_squared(0.1)
	_set_sun_elevation_degrees(10.0)
	await _wait_frames(3)
	var info_clamped: Dictionary = _mma.get_shadow_light_info()
	_expect(absf(float(info_clamped.get("solar_softness_scale", 0.0)) - (SUN_ANGULAR_DIAMETER / 0.1)) < 0.001, "min_elevation_squared_clamp", "scale=%.5f" % float(info_clamped.get("solar_softness_scale", 0.0)))
	_mma.set_sat_min_elevation_squared(0.0019)

	# Caster height and angular diameter round-trip.
	_mma.set_sat_penumbra_caster_height(2.4)
	_expect(is_equal_approx(_mma.get_sat_penumbra_caster_height(), 2.4), "caster_height_roundtrip")
	_mma.set_sat_sun_angular_diameter(0.01)
	_expect(is_equal_approx(_mma.get_sat_sun_angular_diameter(), 0.01), "angular_diameter_roundtrip")
	_mma.set_sat_sun_angular_diameter(SUN_ANGULAR_DIAMETER)
	_mma.set_sat_penumbra_caster_height(1.8)
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_HARD)
	_expect(_mma.get_sat_penumbra_mode() == MultiMeshAnimator3D.SAT_PENUMBRA_HARD, "mode_roundtrip_hard")
	_mma.set_sat_penumbra_height_gradient_enabled(false)
	_expect(not _mma.is_sat_penumbra_height_gradient_enabled(), "height_gradient_roundtrip")
	_mma.set_sat_penumbra_height_gradient_enabled(true)

	# Below horizon: direct solar shadow disabled.
	_sun.rotation_degrees = Vector3(10.0, 0.0, 0.0)
	await _wait_frames(3)
	var below: Dictionary = _mma.get_shadow_light_info()
	_expect(not bool(below.get("sun_above_horizon", true)), "sun_below_horizon_flag")
	_expect(is_zero_approx(_mma.get_shadow_penumbra_world_width()), "sun_below_horizon_width_zero")
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_PHYSICAL)


func _run_visual_checks() -> void:
	# Large caster height makes all elevation widths resolvable at 6 m ortho view.
	_mma.set_sat_penumbra_caster_height(3.0)
	_mma.set_sat_max_penumbra_world_width(2.0)
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_PHYSICAL)
	# Uniform caster height for the elevation sweep isolates the solar-width law.
	_mma.set_sat_penumbra_height_gradient_enabled(false)
	_mma.set_sat_shadows_enabled(false)
	_set_sun_elevation_degrees(30.0)
	await _wait_frames(4)
	var no_sat := await _capture("sat_penumbra_background.png")
	_mma.set_sat_shadows_enabled(true)
	await _wait_frames(2)

	# Overlapping shadow sheets must keep the darkest single layer (MIN blend).
	_set_sun_elevation_degrees(15.0)
	await _wait_frames(4)
	var single_shadow := await _capture("sat_penumbra_overlap_single.png")
	var single_stats := _shadow_stats(single_shadow, no_sat)
	var overlap_id := _mma.add_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), _rig, -1)
	_mma.stop(overlap_id)
	_mma.set_entity_sat_shadow(overlap_id, SAT_ATLAS_PATH)
	await _wait_frames(4)
	var overlap_shadow := await _capture("sat_penumbra_overlap_double.png")
	var overlap_stats := _shadow_stats(overlap_shadow, no_sat)
	var overlap_diff := _diff_count(single_shadow, overlap_shadow)
	print("SAT_PENUMBRA_OVERLAP single_max=%.3f overlap_max=%.3f diff=%d" % [float(single_stats["max_diff"]), float(overlap_stats["max_diff"]), overlap_diff])
	_expect(overlap_diff < 20, "overlap_identical_shadow_no_stacking", "diff=%d" % overlap_diff)
	_expect(float(overlap_stats["max_diff"]) <= float(single_stats["max_diff"]) * 1.02, "overlap_darkness_not_increased", "single=%.4f overlap=%.4f" % [float(single_stats["max_diff"]), float(overlap_stats["max_diff"])])
	_mma.clear_entity_sat_shadow(overlap_id)
	_mma.remove_entity(overlap_id)
	await _wait_frames(3)

	# Smooth sun motion: rotating across an orientation-row boundary and tilting
	# across an elevation-band boundary must not snap the shadow direction/length.
	_camera.size = 10.0
	_mma.set_sat_penumbra_caster_height(3.0)
	_set_sun_angles(45.0, 0.0)
	await _wait_frames(4)
	var prev_centroid := Vector2.ZERO
	var prev_angle := 0.0
	var max_angle_step := 0.0
	for step in 11:
		var yaw := float(step) * 2.25
		_set_sun_angles(45.0, yaw)
		await _wait_frames(3)
		var img := await _capture("")
		var centroid_data := _shadow_centroid(img, no_sat)
		var centroid: Vector2 = centroid_data["centroid"]
		_expect(int(centroid_data["count"]) > 50, "sun_yaw_shadow_visible_%d" % step)
		var relative := centroid - Vector2(float(img.get_width()) * 0.5, float(img.get_height()) * 0.5)
		var angle := rad_to_deg(atan2(relative.x, -relative.y))
		if step > 0:
			var delta_angle := absf(angle_difference(deg_to_rad(prev_angle), deg_to_rad(angle)))
			max_angle_step = maxf(max_angle_step, rad_to_deg(delta_angle))
		prev_centroid = centroid
		prev_angle = angle
	print("SAT_PENUMBRA_SMOOTH_YAW max_step_deg=%.2f" % max_angle_step)
	_expect(max_angle_step < 6.0, "sun_yaw_shadow_smooth_across_row", "max_step=%.2f" % max_angle_step)

	_camera.size = 16.0
	_set_sun_angles(24.0, 0.0)
	await _wait_frames(4)
	var prev_distance := 0.0
	var max_distance_ratio := 0.0
	for step in 9:
		var elev := 24.0 + float(step) * 0.5
		_set_sun_angles(elev, 0.0)
		await _wait_frames(3)
		var img := await _capture("")
		var centroid_data := _shadow_centroid(img, no_sat)
		var centroid: Vector2 = centroid_data["centroid"]
		var relative := centroid - Vector2(float(img.get_width()) * 0.5, float(img.get_height()) * 0.5)
		var distance := relative.length()
		if step > 0 and prev_distance > 1e-4:
			max_distance_ratio = maxf(max_distance_ratio, absf(distance - prev_distance) / prev_distance)
		prev_distance = distance
	print("SAT_PENUMBRA_SMOOTH_ELEV max_ratio=%.3f" % max_distance_ratio)
	_expect(max_distance_ratio < 0.08, "sun_elevation_shadow_smooth_across_band", "max_ratio=%.3f" % max_distance_ratio)

	# High-sun band boundary (78 deg, band7 -> band8) crisp shadow continuity.
	_camera.size = 4.0
	_set_sun_angles(77.0, 0.0)
	await _wait_frames(4)
	var prev_high_distance := 0.0
	var max_high_ratio := 0.0
	for step in 5:
		var elev := 77.0 + float(step) * 0.5
		_set_sun_angles(elev, 0.0)
		await _wait_frames(3)
		var img := await _capture("")
		var centroid_data := _shadow_centroid(img, no_sat)
		var centroid: Vector2 = centroid_data["centroid"]
		var relative := centroid - Vector2(float(img.get_width()) * 0.5, float(img.get_height()) * 0.5)
		var distance := relative.length()
		if step > 0 and prev_high_distance > 1e-4:
			var ratio_step := absf(distance - prev_high_distance) / prev_high_distance
			print("SAT_PENUMBRA_HIGH_STEP elev=%.1f dist=%.2f prev=%.2f ratio=%.3f" % [elev, distance, prev_high_distance, ratio_step])
			max_high_ratio = maxf(max_high_ratio, ratio_step)
		prev_high_distance = distance
	print("SAT_PENUMBRA_SMOOTH_HIGH_SUN max_ratio=%.3f" % max_high_ratio)
	_expect(max_high_ratio < 0.45, "sun_high_elevation_shadow_smooth_across_band", "max_ratio=%.3f" % max_high_ratio)
	_camera.size = 6.0

	var elevations := [90.0, 60.0, 45.0, 30.0, 20.0, 15.0, 10.0]
	var soft_by_elev := {}
	var shadow_by_elev := {}
	for elev in elevations:
		_set_sun_elevation_degrees(elev)
		await _wait_frames(4)
		var img := await _capture("sat_penumbra_physical_elev_%02d.png" % int(elev))
		var stats := _shadow_stats(img, no_sat)
		soft_by_elev[int(elev)] = int(stats["soft"])
		shadow_by_elev[int(elev)] = int(stats["shadow"])
		print("SAT_PENUMBRA_ELEV elev=%d shadow=%d soft=%d max=%.3f" % [int(elev), int(stats["shadow"]), int(stats["soft"]), float(stats["max_diff"])])
		_expect(int(stats["shadow"]) > 100, "shadow_visible_%d" % int(elev), "shadow=%d" % int(stats["shadow"]))

	# Nonlinear softening: low sun must be much softer than high sun.
	_expect(int(soft_by_elev[10]) > int(soft_by_elev[20]), "soft_10_gt_20", "%d > %d" % [int(soft_by_elev[10]), int(soft_by_elev[20])])
	_expect(int(soft_by_elev[20]) > int(soft_by_elev[30]), "soft_20_gt_30", "%d > %d" % [int(soft_by_elev[20]), int(soft_by_elev[30])])
	_expect(int(soft_by_elev[30]) > int(soft_by_elev[60]), "soft_30_gt_60", "%d > %d" % [int(soft_by_elev[30]), int(soft_by_elev[60])])
	_expect(float(soft_by_elev[10]) / maxf(float(soft_by_elev[30]), 1.0) > 2.0, "soft_width_nonlinear", "%d/%d" % [int(soft_by_elev[10]), int(soft_by_elev[30])])

	# Hard mode preserves the narrow edge; legacy curve uses texel-space softness.
	_set_sun_elevation_degrees(30.0)
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_HARD)
	await _wait_frames(4)
	var hard_img := await _capture("sat_penumbra_hard_elev_30.png")
	var hard_stats := _shadow_stats(hard_img, no_sat)
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_LEGACY)
	await _wait_frames(4)
	var legacy_img := await _capture("sat_penumbra_legacy_elev_30.png")
	var legacy_stats := _shadow_stats(legacy_img, no_sat)
	_expect(int(soft_by_elev[30]) > int(hard_stats["soft"]) * 1.3, "physical_softer_than_hard", "physical=%d hard=%d" % [int(soft_by_elev[30]), int(hard_stats["soft"])])
	_expect(int(legacy_stats["soft"]) > int(soft_by_elev[30]), "legacy_texel_curve_distinct", "legacy=%d physical=%d" % [int(legacy_stats["soft"]), int(soft_by_elev[30])])

	# Height gradient changes the shadow and keeps foot contact sharper.
	_mma.set_sat_penumbra_mode(MultiMeshAnimator3D.SAT_PENUMBRA_PHYSICAL)
	_set_sun_elevation_degrees(20.0)
	_mma.set_sat_penumbra_height_gradient_enabled(true)
	await _wait_frames(4)
	var gradient_on := await _capture("sat_penumbra_gradient_on_elev_20.png")
	_mma.set_sat_penumbra_height_gradient_enabled(false)
	await _wait_frames(4)
	var gradient_off := await _capture("sat_penumbra_gradient_off_elev_20.png")
	var gradient_diff := _diff_count(gradient_on, gradient_off)
	var gradient_on_stats := _shadow_stats(gradient_on, no_sat)
	var gradient_off_stats := _shadow_stats(gradient_off, no_sat)
	print("SAT_PENUMBRA_GRADIENT on_soft=%d off_soft=%d diff=%d" % [int(gradient_on_stats["soft"]), int(gradient_off_stats["soft"]), gradient_diff])
	_expect(gradient_diff > 100, "height_gradient_changes_shadow", "diff=%d" % gradient_diff)
	_expect(int(gradient_on_stats["soft"]) < int(gradient_off_stats["soft"]), "height_gradient_reduces_softness", "on=%d off=%d" % [int(gradient_on_stats["soft"]), int(gradient_off_stats["soft"])])
	_mma.set_sat_penumbra_height_gradient_enabled(true)

	# Sun below horizon hides direct SAT shadow in physical mode.
	_sun.rotation_degrees = Vector3(10.0, 0.0, 0.0)
	await _wait_frames(4)
	var below_img := await _capture("sat_penumbra_sun_below_horizon.png")
	var below_stats := _shadow_stats(below_img, no_sat)
	_expect(int(below_stats["shadow"]) == 0, "sun_below_horizon_no_shadow", "shadow=%d" % int(below_stats["shadow"]))

	# Smooth sun sweep across elevation bands never drops the shadow.
	_mma.set_sat_penumbra_caster_height(1.8)
	_mma.set_sat_penumbra_height_gradient_enabled(false)
	var sweep := [80.0, 70.0, 60.0, 50.0, 40.0, 30.0, 20.0, 15.0, 10.0]
	for elev in sweep:
		_set_sun_elevation_degrees(elev)
		await _wait_frames(4)
		var img := await _capture("")
		var stats := _shadow_stats(img, no_sat)
		print("SAT_PENUMBRA_SWEEP elev=%d shadow=%d soft=%d" % [int(elev), int(stats["shadow"]), int(stats["soft"])])
		_expect(int(stats["shadow"]) > 100, "sweep_shadow_present_%d" % int(elev), "shadow=%d" % int(stats["shadow"]))


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)

	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.8, 0.8, 0.8)
	var world_env := WorldEnvironment.new()
	world_env.environment = env
	add_child(world_env)

	_sun = DirectionalLight3D.new()
	_sun.rotation_degrees = Vector3(-40.0, 0.0, 0.0)
	_sun.light_energy = 1.0
	add_child(_sun)

	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	_camera.size = 6.0
	_camera.near = 0.1
	_camera.far = 50.0
	_camera.position = Vector3(0.0, 10.0, 0.0)
	_camera.rotation_degrees = Vector3(-90.0, 0.0, 0.0)
	_camera.current = true
	add_child(_camera)

	await _build_population()
	if _id <= 0:
		get_tree().quit(1)
		return
	await _run_math_checks()
	await _run_visual_checks()

	print("SAT_PENUMBRA_TEST done=1 passed=%d failed=%d out=%s" % [_passed, _failed, _out_dir])
	get_tree().quit(1 if _failed > 0 else 0)
