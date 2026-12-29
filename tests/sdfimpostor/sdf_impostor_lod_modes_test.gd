extends Node3D

## Correctness validation for CameraDistance, ScreenEccentricity, GroundFocus and AdaptiveHybrid LOD.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"

var _camera: Camera3D
var _mma: MultiMeshAnimator3D
var _settings: SdfLodSettings
var _ids: Array[int] = []
var _center_id := 0
var _right_id := 0
var _left_id := 0
var _far_id := 0
var _behind_id := 0
var _failed := 0
var _camera_far_shadow_level := -1
var _camera_far_animation_level := -1
var _terrain_height_queries := 0
var _terrain_focus_queries := 0
var _terrain_base_height := 0.0
var _terrain_focus_enabled := true


class TestTerrainCallbacks:
	extends RefCounted
	var owner: Node
	var height_queries := 0
	var focus_queries := 0
	var base_height := 0.0
	var focus_enabled := true

	func height_at(p_xz: Vector2) -> float:
		height_queries += 1
		return base_height

	func focus_at(p_origin: Vector3, p_direction: Vector3) -> Variant:
		focus_queries += 1
		if not focus_enabled:
			return null
		if absf(p_direction.y) <= 0.000001:
			return null
		var t := (base_height - p_origin.y) / p_direction.y
		if t <= 0.0:
			return null
		return p_origin + p_direction * t


var _callbacks: TestTerrainCallbacks


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_setup_scene()
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "LodModesPopulation"
	add_child(_mma)
	await get_tree().process_frame
	if not _create_entities():
		print("SDF_LOD_MODES_TEST_DONE failed=1 setup=entity")
		get_tree().quit(1)
		return
	_settings = _mma.get_lod_settings()
	_settings.set_ground_focus_thresholds(PackedFloat32Array([48.0, 96.0]))
	_mma.set_lod_hysteresis(0.0)
	_mma.set_lod_transition_duration(0.0)
	_mma.set_all_entity_lod_distances(96.0)
	await _wait_frames(2)

	await _test_camera_distance()
	await _test_screen_eccentricity()
	await _test_ground_focus()
	await _test_adaptive_hybrid()
	await _test_projected_size()
	await _test_hysteresis()
	await _test_runtime_switching()

	print("SDF_LOD_MODES_TEST_DONE failed=%d" % _failed)
	get_tree().quit(0 if _failed == 0 else 1)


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
	var sun := DirectionalLight3D.new()
	sun.light_energy = 1.1
	sun.rotation_degrees = Vector3(-50.0, -30.0, 0.0)
	add_child(sun)
	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = 60.0
	_camera.near = 0.05
	_camera.far = 500.0
	add_child(_camera)
	_camera.current = true
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)


func _create_entities() -> bool:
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
		return false
	var clip_id := rig.find_animation(StringName("Walk"))
	var positions := [
		Vector3(0.0, 0.85, 0.0),
		Vector3(8.0, 0.85, 0.0),
		Vector3(-8.0, 0.85, 0.0),
		Vector3(0.0, 0.85, -25.0),
		Vector3(0.0, 0.85, 25.0),
	]
	for pos in positions:
		var entity := _mma.add_entity(Transform3D(Basis.IDENTITY, pos), rig, clip_id)
		if entity <= 0:
			return false
		_mma.stop(entity)
		_mma.set_animation_phase(entity, 0.25)
		_mma.set_entity_impostor_archetype(entity, MANIFEST_PATH, 0)
		_ids.append(entity)
	_center_id = _ids[0]
	_right_id = _ids[1]
	_left_id = _ids[2]
	_far_id = _ids[3]
	_behind_id = _ids[4]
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
	if node is MeshInstance3D and (node as MeshInstance3D).get_skin() != null:
		return node as MeshInstance3D
	for child in node.get_children():
		var found := _find_skinned_mesh(child)
		if found != null:
			return found
	return null


func _place_perspective(p_position: Vector3, p_target: Vector3, p_fov: float) -> void:
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = p_fov
	_camera.position = p_position
	_camera.look_at(p_target, Vector3.UP)


func _place_orthographic(p_position: Vector3, p_target: Vector3, p_size: float) -> void:
	_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	_camera.size = p_size
	_camera.position = p_position
	_camera.look_at(p_target, Vector3.UP)


func _wait_frames(p_count: int) -> void:
	for i in range(p_count):
		await get_tree().process_frame


func _expect(p_label: String, p_condition: bool, p_detail := "") -> void:
	if p_condition:
		print("SDF_LOD_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		print("SDF_LOD_TEST_FAILED %s %s" % [p_label, p_detail])


func _is_impostor(p_id: int) -> bool:
	return _mma.get_entity_representation(p_id) == MultiMeshAnimator3D.REPRESENTATION_SDF_IMPOSTOR


func _is_vat(p_id: int) -> bool:
	return _mma.get_entity_representation(p_id) == MultiMeshAnimator3D.REPRESENTATION_BONEVAT_BATCH


func _summary() -> String:
	var info: Dictionary = _mma.get_lod_debug_info()
	return "center=%d right=%d left=%d far=%d behind=%d mode=%s tiers=%s focus=%s" % [
		_mma.get_entity_representation(_center_id), _mma.get_entity_representation(_right_id),
		_mma.get_entity_representation(_left_id), _mma.get_entity_representation(_far_id),
		_mma.get_entity_representation(_behind_id), str(info.get("selection_mode_name", "")),
		str(info.get("tier_counts", [])), str(info.get("focus_valid", false)),
	]


func _reset_positions() -> void:
	_mma.set_entity_transform(_center_id, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.85, 0.0)))
	_mma.set_entity_transform(_right_id, Transform3D(Basis.IDENTITY, Vector3(8.0, 0.85, 0.0)))
	_mma.set_entity_transform(_left_id, Transform3D(Basis.IDENTITY, Vector3(-8.0, 0.85, 0.0)))
	_mma.set_entity_transform(_far_id, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.85, -25.0)))
	_mma.set_entity_transform(_behind_id, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.85, 25.0)))


func _test_camera_distance() -> void:
	print("SDF_LOD_TEST_STAGE camera_distance")
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_CAMERA_DISTANCE)
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)
	_mma.set_all_entity_lod_distances(8.0)
	await _wait_frames(2)
	_expect("camera_far_threshold_impostor", _is_impostor(_center_id) and _is_impostor(_far_id), _summary())
	_mma.set_all_entity_lod_distances(96.0)
	await _wait_frames(2)
	_expect("camera_default_all_far_vat", _is_vat(_center_id) and _is_vat(_right_id) and _is_vat(_far_id), _summary())
	var info: Dictionary = _mma.get_lod_debug_info()
	_expect("camera_mode_reported", str(info.get("selection_mode_name", "")) == "CameraDistance", str(info.get("selection_mode_name", "")))
	_mma.set_all_entity_lod_distances(20.0)
	await _wait_frames(2)
	_expect("camera_per_entity_threshold_split", _is_vat(_center_id) and _is_vat(_right_id) and _is_impostor(_far_id), _summary())
	_camera_far_shadow_level = _mma.get_entity_lod_shadow_level(_far_id)
	_camera_far_animation_level = _mma.get_entity_lod_animation_level(_far_id)
	_expect("camera_shared_systems_resolved", _camera_far_shadow_level > 0 and _camera_far_animation_level > 0, "shadow=%d anim=%d" % [_camera_far_shadow_level, _camera_far_animation_level])
	_mma.set_all_entity_lod_distances(96.0)
	_mma.set_entity_lod_distance(_center_id, 0.0)
	_mma.set_entity_lod_distance(_right_id, 0.0)
	_mma.set_entity_lod_distance(_left_id, 0.0)
	_mma.set_entity_lod_distance(_far_id, 0.0)
	_mma.set_entity_lod_distance(_behind_id, 0.0)
	_mma.set_all_entity_lod_distances(96.0)


func _test_screen_eccentricity() -> void:
	print("SDF_LOD_TEST_STAGE screen_eccentricity")
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_SCREEN_ECCENTRICITY)
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("eccentricity_center_far_stays_vat", _is_vat(_center_id) and _is_vat(_far_id), _summary())
	_expect("eccentricity_edge_switches_impostor", _is_impostor(_right_id) and _is_impostor(_left_id), _summary())
	_expect("eccentricity_behind_camera_impostor", _is_impostor(_behind_id), _summary())
	_expect("eccentricity_tiers", _mma.get_entity_lod_tier(_center_id) == 0 and _mma.get_entity_lod_tier(_right_id) == 2, _summary())
	_expect("eccentricity_changes_shadow_level", _mma.get_entity_lod_shadow_level(_far_id) == 0 and _mma.get_entity_lod_shadow_level(_right_id) == 3 and _camera_far_shadow_level > 0, "far=%d camera_far=%d right=%d" % [_mma.get_entity_lod_shadow_level(_far_id), _camera_far_shadow_level, _mma.get_entity_lod_shadow_level(_right_id)])
	_expect("eccentricity_changes_animation_level", _mma.get_entity_lod_animation_level(_far_id) == 0 and _mma.get_entity_lod_animation_level(_right_id) == 3 and _camera_far_animation_level > 0, "far=%d camera_far=%d right=%d" % [_mma.get_entity_lod_animation_level(_far_id), _camera_far_animation_level, _mma.get_entity_lod_animation_level(_right_id)])
	var info: Dictionary = _mma.get_lod_debug_info()
	_expect("eccentricity_context_valid", bool(info.get("context_valid", false)) and str(info.get("selection_mode_name", "")) == "ScreenEccentricity", str(info.get("selection_mode_name", "")))

	_place_orthographic(Vector3(0.0, 10.0, 20.0), Vector3(0.0, 0.85, 0.0), 10.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("orthographic_reported", bool(info.get("orthographic", false)), str(info.get("orthographic", false)))
	_expect("orthographic_center_vat", _is_vat(_center_id), _summary())
	_expect("orthographic_edge_impostor", _is_impostor(_right_id), _summary())

	# Discrete mode switches at the middle radius with no continuous fade domain.
	_settings.set_continuous_eccentricity(false)
	await _wait_frames(2)
	_expect("eccentricity_discrete_center_vat", _is_vat(_center_id), _summary())
	_expect("eccentricity_discrete_edge_impostor", _is_impostor(_right_id), _summary())
	_settings.set_continuous_eccentricity(true)
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)


func _test_ground_focus() -> void:
	print("SDF_LOD_TEST_STAGE ground_focus")
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_GROUND_FOCUS)
	_settings.set_reference_ground_height(0.0)
	_place_perspective(Vector3(0.0, 40.0, 20.0), Vector3(0.0, 0.85, 0.0), 50.0)
	_mma.set_entity_transform(_right_id, Transform3D(Basis.IDENTITY, Vector3(60.0, 0.85, 0.0)))
	_mma.set_entity_transform(_far_id, Transform3D(Basis.IDENTITY, Vector3(110.0, 0.85, 0.0)))
	await _wait_frames(2)
	var info: Dictionary = _mma.get_lod_debug_info()
	var focus: Vector3 = info.get("focus_point", Vector3.ZERO)
	_expect("ground_focus_valid", bool(info.get("focus_valid", false)), str(info.get("focus_valid", false)))
	_expect("ground_focus_near_origin", absf(focus.x) < 1.0 and absf(focus.z) < 2.0, "focus=(%.3f,%.3f,%.3f)" % [focus.x, focus.y, focus.z])
	_expect("ground_focus_near_vat", _is_vat(_center_id), _summary())
	_expect("ground_focus_mid_tier1_vat", _is_vat(_right_id) and _mma.get_entity_lod_tier(_right_id) == 1, _summary())
	_expect("ground_focus_far_impostor", _is_impostor(_far_id) and _mma.get_entity_lod_tier(_far_id) == 2, _summary())
	_expect("ground_focus_flat_no_terrain_queries", int(info.get("terrain_focus_queries", 0)) == 0 and int(info.get("terrain_height_queries", 0)) == 0, str(info.get("terrain_focus_queries", 0)))

	# Terrain callbacks: exactly one centre focus query per camera update, no per-entity query.
	_callbacks = TestTerrainCallbacks.new()
	_callbacks.owner = self
	_mma.set_lod_terrain_height_callable(Callable(_callbacks, "height_at"))
	_mma.set_lod_terrain_focus_callable(Callable(_callbacks, "focus_at"))
	await _wait_frames(3)
	info = _mma.get_lod_debug_info()
	_expect("ground_focus_callable_used", _callbacks.focus_queries == 3, "focus_queries=%d" % _callbacks.focus_queries)
	_expect("ground_focus_height_not_queried", _callbacks.height_queries == 0, "height_queries=%d" % _callbacks.height_queries)
	_expect("ground_focus_callable_valid", bool(info.get("focus_valid", false)) and _is_impostor(_far_id), _summary())

	_callbacks.focus_enabled = false
	_mma.set_lod_terrain_focus_callable(Callable(_callbacks, "focus_at"))
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("ground_focus_miss_invalid_no_cache", not bool(info.get("focus_valid", false)) and int(info.get("evaluated_entities", -1)) == 0, _summary())
	_expect("ground_focus_miss_no_focus_retry", _callbacks.focus_queries >= 3, "focus_queries=%d" % _callbacks.focus_queries)

	_mma.set_lod_terrain_focus_callable(Callable())
	_mma.set_lod_terrain_height_callable(Callable())
	_reset_positions()
	_settings.set_reference_ground_height(0.0)


func _test_adaptive_hybrid() -> void:
	print("SDF_LOD_TEST_STAGE adaptive_hybrid")
	_reset_positions()
	_mma.set_all_entity_lod_distances(96.0)
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_ADAPTIVE_HYBRID)
	_callbacks = TestTerrainCallbacks.new()
	_callbacks.owner = self
	_callbacks.base_height = 0.0
	_mma.set_lod_terrain_height_callable(Callable(_callbacks, "height_at"))
	_mma.set_lod_terrain_focus_callable(Callable())
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.85, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	var info: Dictionary = _mma.get_lod_debug_info()
	_expect("hybrid_ground_altitude", absf(float(info.get("camera_altitude", -1.0)) - 1.0) < 0.01, "altitude=%.3f" % float(info.get("camera_altitude", -1.0)))
	_expect("hybrid_ground_camera_dominates", float(info.get("altitude_blend", -1.0)) < 0.001 and float(info.get("eccentricity_blend", -1.0)) < 0.001, "blend=%.3f ecc=%.3f" % [float(info.get("altitude_blend", -1.0)), float(info.get("eccentricity_blend", -1.0))])
	_expect("hybrid_ground_edge_vat", _is_vat(_right_id) and _is_vat(_behind_id), _summary())
	var query_before := _callbacks.height_queries
	await _wait_frames(3)
	_expect("hybrid_one_height_query_per_update", _callbacks.height_queries - query_before == 3, "delta=%d" % (_callbacks.height_queries - query_before))

	_mma.set_entity_transform(_right_id, Transform3D(Basis.IDENTITY, Vector3(100.0, 0.85, 0.0)))
	_place_perspective(Vector3(0.0, 100.0, 10.0), Vector3(0.0, 0.85, 0.85), 60.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_high_altitude_blend", float(info.get("altitude_blend", 0.0)) > 0.6 and float(info.get("eccentricity_blend", 0.0)) > 0.6, "alt=%.2f blend=%.3f ecc=%.3f" % [float(info.get("camera_altitude", 0.0)), float(info.get("altitude_blend", 0.0)), float(info.get("eccentricity_blend", 0.0))])
	_expect("hybrid_high_center_vat", _is_vat(_center_id), _summary())
	_expect("hybrid_high_edge_impostor", _is_impostor(_right_id), _summary())

	# Intermediate altitude/tilt must blend between camera-distance and foveated.
	_reset_positions()
	_place_perspective(Vector3(0.0, 45.0, 55.0), Vector3(0.0, 0.85, 0.0), 50.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	var medium_blend := float(info.get("mode_blend", 0.0))
	_expect("hybrid_medium_blend_between", medium_blend > 0.1 and medium_blend < 0.9, "alt=%.1f tilt=%.1f%% blend=%.3f ecc=%.3f" % [
		float(info.get("altitude_component_blend", 0.0)), float(info.get("tilt_component_blend", 0.0)) * 100.0,
		medium_blend, float(info.get("eccentricity_blend", 0.0))])

	# High but horizontal camera: tilt component gates foveation back to distance.
	_place_perspective(Vector3(0.0, 50.0, 10.0), Vector3(0.0, 50.0, 0.0), 60.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_horizontal_altitude_active", float(info.get("altitude_component_blend", 0.0)) > 0.1, "alt_comp=%.3f" % float(info.get("altitude_component_blend", 0.0)))
	_expect("hybrid_horizontal_tilt_zero", float(info.get("tilt_component_blend", 0.0)) < 0.01 and float(info.get("mode_blend", 0.0)) < 0.01, "tilt=%.3f blend=%.3f" % [
		float(info.get("tilt_component_blend", 0.0)), float(info.get("mode_blend", 0.0))])
	_expect("hybrid_horizontal_camera_distance", _is_vat(_right_id), _summary())

	_mma.set_entity_transform(_right_id, Transform3D(Basis.IDENTITY, Vector3(100.0, 0.85, 0.0)))
	_place_perspective(Vector3(0.0, 100.0, 10.0), Vector3(0.0, 0.85, 0.85), 60.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_high_altitude_after_horizontal", float(info.get("mode_blend", 0.0)) > 0.6 and _is_impostor(_right_id), "blend=%.3f %s" % [float(info.get("mode_blend", 0.0)), _summary()])
	_callbacks.base_height = 30.0
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_altitude_relative_to_terrain", absf(float(info.get("camera_altitude", 0.0)) - 70.0) < 0.01, "altitude=%.3f" % float(info.get("camera_altitude", 0.0)))
	_callbacks.base_height = 0.0

	# Manual blend overrides altitude adaptation.
	_settings.set_use_automatic_altitude_blend(false)
	_settings.set_hybrid_manual_blend(1.0)
	_reset_positions()
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_manual_full_eccentricity", absf(float(info.get("eccentricity_blend", 0.0)) - 1.0) < 0.001, "ecc=%.3f" % float(info.get("eccentricity_blend", 0.0)))
	_expect("hybrid_manual_edge_impostor", _is_impostor(_right_id), _summary())
	_settings.set_hybrid_manual_blend(0.0)
	await _wait_frames(2)
	_expect("hybrid_manual_zero_camera", _is_vat(_right_id), _summary())
	_settings.set_use_automatic_altitude_blend(true)
	_settings.set_hybrid_manual_blend(0.5)

	# Zero camera weight lets eccentricity dominate even at ground-level altitude.
	_settings.set_camera_distance_weight(0.0)
	_settings.set_screen_eccentricity_weight(1.0)
	await _wait_frames(2)
	info = _mma.get_lod_debug_info()
	_expect("hybrid_zero_camera_weight_full_eccentricity", absf(float(info.get("eccentricity_blend", 0.0)) - 1.0) < 0.001, "ecc=%.3f" % float(info.get("eccentricity_blend", 0.0)))
	_expect("hybrid_zero_camera_weight_edge_impostor", _is_impostor(_right_id), _summary())
	_settings.set_camera_distance_weight(1.0)
	_settings.set_screen_eccentricity_weight(1.0)
	_mma.set_lod_terrain_height_callable(Callable())


func _test_projected_size() -> void:
	print("SDF_LOD_TEST_STAGE projected_size")
	_reset_positions()
	_mma.set_all_entity_lod_distances(96.0)
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_CAMERA_DISTANCE)
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("projected_size_off_far_vat", _is_vat(_far_id), _summary())
	_settings.set_use_projected_size(true)
	_settings.set_projected_size_threshold_pixels(70.0)
	await _wait_frames(2)
	_expect("projected_size_small_far_impostor", _is_impostor(_far_id), _summary())
	_expect("projected_size_large_center_vat", _is_vat(_center_id) and _is_vat(_right_id), _summary())
	_settings.set_use_projected_size(false)
	await _wait_frames(2)
	_expect("projected_size_off_restores_far_vat", _is_vat(_far_id), _summary())


func _test_hysteresis() -> void:
	print("SDF_LOD_TEST_STAGE hysteresis")
	_reset_positions()
	_mma.set_all_entity_lod_distances(0.0)
	_mma.set_entity_lod_distance(_center_id, 10.0)
	_mma.set_lod_hysteresis(0.2)
	_settings.set_selection_mode(SdfLodSettings.LOD_SELECTION_CAMERA_DISTANCE)
	_place_perspective(Vector3(0.0, 1.0, 10.5), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("hysteresis_inside_band_from_vat_stays_vat", _is_vat(_center_id), _summary())
	_place_perspective(Vector3(0.0, 1.0, 13.0), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("hysteresis_outside_upper_switches", _is_impostor(_center_id), _summary())
	_place_perspective(Vector3(0.0, 1.0, 9.5), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("hysteresis_inside_band_from_impostor_stays", _is_impostor(_center_id), _summary())
	_place_perspective(Vector3(0.0, 1.0, 7.0), Vector3(0.0, 0.85, 0.0), 60.0)
	await _wait_frames(2)
	_expect("hysteresis_outside_lower_switches", _is_vat(_center_id), _summary())
	_mma.set_lod_hysteresis(0.0)
	_mma.set_all_entity_lod_distances(96.0)
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)


func _test_runtime_switching() -> void:
	print("SDF_LOD_TEST_STAGE runtime_switching")
	_reset_positions()
	_place_perspective(Vector3(0.0, 1.0, 10.0), Vector3(0.0, 0.85, 0.0), 60.0)
	var names := ["CameraDistance", "ScreenEccentricity", "GroundFocus", "AdaptiveHybrid"]
	for mode in range(4):
		_mma.set_lod_selection_mode(mode)
		await _wait_frames(1)
		var info: Dictionary = _mma.get_lod_debug_info()
		_expect("runtime_mode_%d" % mode, str(info.get("selection_mode_name", "")) == names[mode], str(info.get("selection_mode_name", "")))
	for track in [1, 2, 0]:
		_mma.set_lod_debug_track(track)
		await _wait_frames(1)
		var debug_info: Dictionary = _mma.get_lod_debug_info()
		_expect("debug_track_%d" % track, int(debug_info.get("lod_debug_track", -1)) == track, "track=%d" % int(debug_info.get("lod_debug_track", -1)))
	# AdaptiveHybrid is the engine default mode.
	var fresh_settings = ClassDB.instantiate("SdfLodSettings")
	_expect("adaptive_is_default_mode", int(fresh_settings.get_selection_mode()) == SdfLodSettings.LOD_SELECTION_ADAPTIVE_HYBRID, "mode=%d" % int(fresh_settings.get_selection_mode()))
	# Switch while transitions are active to ensure classification and reversal paths coexist.
	_mma.set_lod_transition_duration(0.4)
	_mma.set_lod_hysteresis(0.1)
	_mma.set_lod_selection_mode(SdfLodSettings.LOD_SELECTION_SCREEN_ECCENTRICITY)
	await _wait_frames(2)
	var first_rep := _mma.get_entity_representation(_right_id)
	_mma.set_lod_selection_mode(SdfLodSettings.LOD_SELECTION_CAMERA_DISTANCE)
	await _wait_frames(2)
	var second_rep := _mma.get_entity_representation(_right_id)
	_expect("runtime_mode_change_while_transition", first_rep != second_rep, "first=%d second=%d %s" % [first_rep, second_rep, _summary()])
	await _wait_frames(45)
	_expect("runtime_mode_change_completes", _is_vat(_right_id) and _is_vat(_center_id), _summary())
	_mma.set_lod_transition_duration(0.0)
	_mma.set_lod_hysteresis(0.0)
