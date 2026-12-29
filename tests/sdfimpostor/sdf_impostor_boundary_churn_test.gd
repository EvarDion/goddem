extends Node3D

## Multi-entity LOD boundary churn test: sweeps the camera across the automatic
## VAT/impostor threshold while many entities crossfade and reverse, checking
## entry accounting and frame coverage for transient dropouts.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const ENTITY_COUNT := 128
const LOD_DISTANCE := 8.0
const HYSTERESIS := 0.15
const TRANSITION_SECONDS := 0.6
const SWEEP_FRAMES := 180
const VIEWPORT_SIZE := Vector2i(512, 512)
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/sdfimpostor/render_churn"
const BACKGROUND_COLOR := Color(0.035, 0.05, 0.08, 1.0)

var _out_dir := DEFAULT_OUT_DIR
var _camera: Camera3D
var _mma: MultiMeshAnimator3D
var _ids := PackedInt64Array()
var _failed := 0
var _saw_vat := false
var _saw_impostor := false
var _saw_transition := false
var _min_non_bg := 1.0
var _max_non_bg := 0.0
var _blank_frames := 0


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	_mma = MultiMeshAnimator3D.new()
	_mma.name = "BoundaryChurnPopulation"
	add_child(_mma)
	await get_tree().process_frame
	if not _create_entities():
		get_tree().quit(1)
		return
	_mma.set_lod_hysteresis(HYSTERESIS)
	_mma.set_lod_transition_duration(TRANSITION_SECONDS)
	for id in _ids:
		_mma.set_entity_lod_distance(id, LOD_DISTANCE)

	for frame in range(SWEEP_FRAMES):
		var phase := float(frame) / float(SWEEP_FRAMES) * TAU * 2.0
		var camera_z := 9.0 + 4.2 * sin(phase)
		var camera_x := 1.5 * cos(phase * 0.5)
		_camera.position = Vector3(camera_x, 1.4, camera_z)
		_camera.look_at(Vector3(0.0, 0.9, 0.0), Vector3.UP)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var image := get_viewport().get_texture().get_image()
		var non_bg := _non_background_fraction(image)
		_min_non_bg = minf(_min_non_bg, non_bg)
		_max_non_bg = maxf(_max_non_bg, non_bg)
		if non_bg < 0.25:
			_blank_frames += 1
			_failed += 1
		if frame % 6 == 0:
			var error := image.save_png(_out_dir.path_join("churn_%03d.png" % frame))
			if error != OK:
				push_error("BOUNDARY_CHURN_TEST_FAILED save frame %d error %d" % [frame, error])
				_failed += 1
		_check_stats(frame, non_bg)

	print("BOUNDARY_CHURN_TEST_RESULT frames=%d vat_seen=%s impostor_seen=%s transition_seen=%s blank_frames=%d min_non_bg=%.4f max_non_bg=%.4f failed=%d" % [
		SWEEP_FRAMES, str(_saw_vat), str(_saw_impostor), str(_saw_transition), _blank_frames,
		_min_non_bg, _max_non_bg, _failed,
	])
	print("BOUNDARY_CHURN_TEST_DONE failed=%d out=%s" % [_failed, _out_dir])
	get_tree().quit(0 if _failed == 0 else 1)


func _check_stats(p_frame: int, p_non_bg: float) -> void:
	var stats: Dictionary = _mma.get_population_statistics()
	var reps: Dictionary = stats.get("representation_counts", {})
	var lod: Dictionary = stats.get("lod", {})
	var impostor: Dictionary = stats.get("impostor", {})
	var render: Dictionary = stats.get("render", {})
	var vat_count := int(reps.get("0", 0))
	var imp_count := int(reps.get("5", 0))
	var transitions := int(lod.get("active_transition_count", 0))
	var body_active := int(render.get("active_batch_entries", 0))
	var attachment_active := int(render.get("active_attachment_batch_entries", 0))
	var impostor_active := int(impostor.get("active_entity_count", 0))
	if vat_count > 0:
		_saw_vat = true
	if imp_count > 0:
		_saw_impostor = true
	if transitions > 0:
		_saw_transition = true
	var ok := true
	var detail := ""
	if vat_count + imp_count != ENTITY_COUNT:
		ok = false
		detail += " representation_total=%d" % (vat_count + imp_count)
	if vat_count > 0 and (body_active <= 0 or attachment_active <= 0):
		ok = false
		detail += " vat_entries_missing=%d/%d" % [body_active, attachment_active]
	if transitions > 0 and (body_active <= 0 or impostor_active <= 0):
		ok = false
		detail += " transition_entries_missing=%d/%d" % [body_active, impostor_active]
	if imp_count > 0 and vat_count == 0 and impostor_active != ENTITY_COUNT:
		ok = false
		detail += " impostor_only_missing=%d" % impostor_active
	if not ok:
		_failed += 1
		print("BOUNDARY_CHURN_FRAME_FAIL frame=%d non_bg=%.4f vat=%d imp=%d transitions=%d body=%d attach=%d imp_active=%d detail=%s" % [
			p_frame, p_non_bg, vat_count, imp_count, transitions, body_active, attachment_active, impostor_active, detail,
		])
	elif p_frame % 20 == 0:
		print("BOUNDARY_CHURN_FRAME frame=%d non_bg=%.4f vat=%d imp=%d transitions=%d body=%d attach=%d imp_active=%d" % [
			p_frame, p_non_bg, vat_count, imp_count, transitions, body_active, attachment_active, impostor_active,
		])


func _non_background_fraction(p_image: Image) -> float:
	var total := 0
	var non_bg := 0
	for y in range(0, p_image.get_height(), 8):
		for x in range(0, p_image.get_width(), 8):
			var pixel := p_image.get_pixel(x, y)
			var delta := absf(pixel.r - BACKGROUND_COLOR.r) + absf(pixel.g - BACKGROUND_COLOR.g) + absf(pixel.b - BACKGROUND_COLOR.b)
			if delta > 0.03:
				non_bg += 1
			total += 1
	return float(non_bg) / float(maxi(total, 1))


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
	var walk := rig.find_animation(StringName("Walk"))
	for i in range(ENTITY_COUNT):
		var col := i % 16
		var row := i / 16
		var pos := Vector3((float(col) - 7.5) * 1.2, 0.0, (float(row) - 3.5) * 1.2)
		var id: int = _mma.add_entity(Transform3D(Basis.IDENTITY, pos), rig, walk)
		if id <= 0:
			return false
		_ids.append(id)
		_mma.stop(id)
		_mma.set_animation_phase(id, 0.25)
		_mma.set_entity_impostor_archetype(id, MANIFEST_PATH, 0)
	return true


func _parse_out_dir() -> String:
	for argument in OS.get_cmdline_user_args():
		if argument.begins_with("--out="):
			return argument.trim_prefix("--out=")
	return DEFAULT_OUT_DIR


func _setup_scene() -> void:
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = BACKGROUND_COLOR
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
	_camera.fov = 35.0
	_camera.near = 0.05
	_camera.far = 150.0
	add_child(_camera)
	_camera.current = true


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
