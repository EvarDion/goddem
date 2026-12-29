extends Node3D

## Automatic LOD dithered crossfade validation for one VAT/impostor entity.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const LOD_DISTANCE := 8.0
const HYSTERESIS := 0.2
const TRANSITION_SECONDS := 0.8
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_transition"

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
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "TransitionPopulation"
	add_child(_mma)
	await get_tree().process_frame

	if not _create_entity():
		get_tree().quit(1)
		return
	_mma.set_lod_hysteresis(HYSTERESIS)
	_mma.set_lod_transition_duration(TRANSITION_SECONDS)
	_mma.set_entity_lod_distance(_id, LOD_DISTANCE)
	var phase_before: float = _mma.get_entity_animation_phase(_id)
	_mma.set_all_entity_lod_distances(48.0)
	_expect_value("bulk_lod_distance_set", absf(_mma.get_entity_lod_distance(_id) - 48.0) < 0.001, "distance=%.3f" % _mma.get_entity_lod_distance(_id))
	_mma.set_all_entity_lod_distances(LOD_DISTANCE)

	_expect_value("default_transition_duration", _mma.get_lod_transition_duration() > 0.0, "duration=%.3f" % _mma.get_lod_transition_duration())

	_place_camera(4.0)
	await _wait_frames(4)
	_expect_value("near_start_vat", _mma.get_entity_representation(_id) == 0, _stats_summary())
	_expect_value("near_no_transition", _transition_count() == 0, _stats_summary())
	_expect_value("near_render_active", _render_body_active() == 10 and _render_attachment_active() == 4, _stats_summary())
	_expect_value("near_impostor_inactive", _impostor_active_entities() == 0, _stats_summary())
	await _capture("transition_up_00_vat.png")

	_place_camera(11.0)
	await _wait_frames(2)
	_expect_value("far_switch_target", _mma.get_entity_representation(_id) == 5, _stats_summary())
	_expect_value("far_transition_started", _transition_count() == 1, _stats_summary())
	_expect_value("far_both_entries_active", _render_body_active() == 10 and _render_attachment_active() == 4 and _impostor_active_entities() == 1, _stats_summary())
	for index in range(1, 10):
		await _wait_frames(2)
		await _capture("transition_up_%02d.png" % index)
		print("SDF_TRANSITION_FRAME up_%02d %s" % [index, _stats_summary()])
	_failed += await _wait_for_no_transitions("far_complete")
	_expect_value("far_complete_impostor", _mma.get_entity_representation(_id) == 5, _stats_summary())
	_expect_value("far_complete_single_entry", _render_body_active() == 0 and _render_attachment_active() == 0 and _impostor_active_entities() == 1, _stats_summary())
	await _capture("transition_up_10_impostor.png")

	_place_camera(5.0)
	await _wait_frames(2)
	_expect_value("near_switch_target", _mma.get_entity_representation(_id) == 0, _stats_summary())
	_expect_value("near_transition_started", _transition_count() == 1, _stats_summary())
	_expect_value("near_both_entries_active", _render_body_active() == 10 and _render_attachment_active() == 4 and _impostor_active_entities() == 1, _stats_summary())
	for index in range(1, 10):
		await _wait_frames(2)
		await _capture("transition_down_%02d.png" % index)
		print("SDF_TRANSITION_FRAME down_%02d %s" % [index, _stats_summary()])
	_failed += await _wait_for_no_transitions("near_complete")
	_expect_value("near_complete_vat", _mma.get_entity_representation(_id) == 0, _stats_summary())
	_expect_value("near_complete_single_entry", _render_body_active() == 10 and _render_attachment_active() == 4 and _impostor_active_entities() == 0, _stats_summary())
	await _capture("transition_down_10_vat.png")

	# Reverse an active crossfade mid-way without snapping or dropping entries.
	_mma.set_entity_lod_distance(_id, 0.0)
	_place_camera(5.0)
	await _wait_frames(1)
	_mma.set_entity_representation(_id, 5)
	await _wait_frames(10)
	_expect_value("reverse_precondition_active", _transition_count() == 1 and _mma.get_entity_representation(_id) == 5, _stats_summary())
	_mma.set_entity_representation(_id, 0)
	await _wait_frames(1)
	_expect_value("reverse_target_vat", _mma.get_entity_representation(_id) == 0, _stats_summary())
	_expect_value("reverse_keeps_transition", _transition_count() == 1, _stats_summary())
	_expect_value("reverse_keeps_both_entries", _render_body_active() == 10 and _impostor_active_entities() == 1, _stats_summary())
	await _wait_frames(2)
	_expect_value("reverse_continues_crossfade", _transition_count() == 1, _stats_summary())
	_failed += await _wait_for_no_transitions("reverse_complete")
	_expect_value("reverse_completes_vat", _mma.get_entity_representation(_id) == 0 and _transition_count() == 0 and _render_body_active() == 10 and _impostor_active_entities() == 0, _stats_summary())
	_mma.set_entity_lod_distance(_id, LOD_DISTANCE)

	_place_camera(11.0)
	await _wait_frames(2)
	_expect_value("sync_transition_started", _transition_count() == 1, _stats_summary())
	_mma.set_entity_visible(_id, false)
	await _wait_frames(1)
	_expect_value("hidden_both_entries_inactive", _render_body_active() == 0 and _render_attachment_active() == 0 and _impostor_active_entities() == 0, _stats_summary())
	_mma.set_entity_visible(_id, true)
	await _wait_frames(1)
	_expect_value("shown_both_entries_active", _render_body_active() == 10 and _render_attachment_active() == 4 and _impostor_active_entities() == 1, _stats_summary())
	_mma.set_animation_phase(_id, 0.25)
	await _wait_frames(1)
	_expect_value("phase_finishes_transition", _transition_count() == 0, _stats_summary())
	_expect_value("phase_keeps_target", _mma.get_entity_representation(_id) == 5 and _render_body_active() == 0 and _render_attachment_active() == 0 and _impostor_active_entities() == 1, _stats_summary())

	var phase_after: float = _mma.get_entity_animation_phase(_id)
	_expect_value("stopped_phase_preserved", absf(phase_after - phase_before) < 0.0001, "before=%.4f after=%.4f" % [phase_before, phase_after])
	print("SDF_TRANSITION_TEST_PHASE before=%.4f after=%.4f" % [phase_before, phase_after])
	print("SDF_TRANSITION_TEST_DONE failed=%d out=%s" % [_failed, _out_dir])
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
		push_error("SDF_TRANSITION_TEST_FAILED rig capture: %s" % rig.get_validation_error())
		return false
	_id = _mma.add_entity(Transform3D(Basis.IDENTITY, Vector3.ZERO), rig, rig.find_animation(StringName("Walk")))
	if _id <= 0:
		push_error("SDF_TRANSITION_TEST_FAILED add_entity")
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


func _wait_frames(count: int) -> void:
	for index in range(count):
		await get_tree().process_frame


func _capture(filename: String) -> void:
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	var error := image.save_png(_out_dir.path_join(filename))
	if error != OK:
		push_error("SDF_TRANSITION_TEST_FAILED save %s error %d" % [filename, error])


func _transition_count() -> int:
	var stats: Dictionary = _mma.get_population_statistics()
	var lod: Dictionary = stats.get("lod", {})
	return int(lod.get("active_transition_count", -1))


func _impostor_active_entities() -> int:
	var stats: Dictionary = _mma.get_population_statistics()
	var impostor: Dictionary = stats.get("impostor", {})
	return int(impostor.get("active_entity_count", -1))


func _render_body_active() -> int:
	var stats: Dictionary = _mma.get_population_statistics()
	var render: Dictionary = stats.get("render", {})
	return int(render.get("active_batch_entries", -1))


func _render_attachment_active() -> int:
	var stats: Dictionary = _mma.get_population_statistics()
	var render: Dictionary = stats.get("render", {})
	return int(render.get("active_attachment_batch_entries", -1))


func _stats_summary() -> String:
	var stats: Dictionary = _mma.get_population_statistics()
	var lod: Dictionary = stats.get("lod", {})
	var impostor: Dictionary = stats.get("impostor", {})
	var render: Dictionary = stats.get("render", {})
	return "transitions=%d render_active=%d/%d impostor_active=%d/%d" % [
		int(lod.get("active_transition_count", -1)),
		int(render.get("active_batch_entries", -1)),
		int(render.get("active_attachment_batch_entries", 0)),
		int(impostor.get("active_entity_count", -1)),
		int(impostor.get("entity_count", -1)),
	]


func _wait_for_no_transitions(label: String) -> int:
	for index in range(240):
		await get_tree().process_frame
		if _transition_count() == 0:
			print("SDF_TRANSITION_STEP %s frames=%d %s" % [label, index + 1, _stats_summary()])
			return 0
	print("SDF_TRANSITION_STEP %s timeout %s" % [label, _stats_summary()])
	return 1


func _expect_value(label: String, condition: bool, detail: String) -> void:
	if not condition:
		_failed += 1
	print("SDF_TRANSITION_CHECK %s ok=%s %s" % [label, str(condition), detail])
