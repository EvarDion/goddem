extends Node3D

## GDR MultiMesh visible-instance count regression test: the persistent GPU
## command stream must rebuild its draw instance count immediately when a
## MultiMesh's visible instance count changes (spatial shard active-count churn
## during mesh/impostor LOD transitions).

const BOX_COUNT := 8
const INITIAL_VISIBLE := 4
const GROWN_VISIBLE := 8
const BACKGROUND_COLOR := Color(0.03, 0.04, 0.06, 1.0)
const DEFAULT_OUT_DIR := "W:/Work/Godot/.tmp/gdr_mm_visible_count"

var _out_dir := DEFAULT_OUT_DIR
var _mm: MultiMesh
var _camera: Camera3D
var _failed := 0
var _passed := 0


func _ready() -> void:
	if Engine.has_method("set_gdr_mode"):
		Engine.call("set_gdr_mode", "enabled")
	_run.call_deferred()


func _parse_out_dir() -> String:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--out="):
			return arg.trim_prefix("--out=")
	return DEFAULT_OUT_DIR


func _expect(p_condition: bool, p_label: String, p_detail: String = "") -> void:
	if p_condition:
		_passed += 1
		print("GDR_MM_VISIBLE_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("GDR_MM_VISIBLE_TEST_FAIL %s %s" % [p_label, p_detail])


func _build_quad_mesh() -> ArrayMesh:
	var vertices := PackedVector3Array([
		Vector3(-0.35, -0.35, 0.0),
		Vector3(0.35, -0.35, 0.0),
		Vector3(0.35, 0.35, 0.0),
		Vector3(-0.35, 0.35, 0.0),
	])
	var indices := PackedInt32Array([0, 1, 2, 0, 2, 3])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func _setup_scene() -> void:
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = BACKGROUND_COLOR
	var world_environment := WorldEnvironment.new()
	world_environment.environment = environment
	add_child(world_environment)
	_camera = Camera3D.new()
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.fov = 45.0
	_camera.near = 0.1
	_camera.far = 50.0
	_camera.position = Vector3(0.0, 0.8, 9.0)
	add_child(_camera)
	_camera.look_at(Vector3(0.0, 0.0, 0.0), Vector3.UP)
	_camera.current = true
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	material.albedo_color = Color(0.95, 0.65, 0.2, 1.0)
	var mesh_instance := MultiMeshInstance3D.new()
	mesh_instance.name = "VisibleCountMultiMesh"
	_mm = MultiMesh.new()
	_mm.transform_format = MultiMesh.TRANSFORM_3D
	_mm.mesh = _build_quad_mesh()
	_mm.instance_count = BOX_COUNT
	_mm.visible_instance_count = INITIAL_VISIBLE
	for i in BOX_COUNT:
		var x := (float(i) - float(BOX_COUNT - 1) * 0.5) * 1.0
		_mm.set_instance_transform(i, Transform3D(Basis.IDENTITY, Vector3(x, 0.0, 0.0)))
	mesh_instance.multimesh = _mm
	mesh_instance.material_override = material
	add_child(mesh_instance)


func _wait_frames(p_count: int) -> void:
	for i in p_count:
		await get_tree().process_frame


func _capture_after_frames(p_count: int) -> Image:
	await _wait_frames(p_count)
	await RenderingServer.frame_post_draw
	return get_viewport().get_texture().get_image()


func _non_background_pixels(p_image: Image) -> int:
	var count := 0
	for y in range(0, p_image.get_height(), 2):
		for x in range(0, p_image.get_width(), 2):
			var pixel := p_image.get_pixel(x, y)
			var delta := absf(pixel.r - BACKGROUND_COLOR.r) + absf(pixel.g - BACKGROUND_COLOR.g) + absf(pixel.b - BACKGROUND_COLOR.b)
			if delta > 0.05:
				count += 1
	return count


func _run() -> void:
	_out_dir = _parse_out_dir()
	DirAccess.make_dir_recursive_absolute(_out_dir)
	_setup_scene()
	await _wait_frames(20)
	var stages: Dictionary = {}
	if Engine.has_method("get_gdr_effective_stages"):
		stages = Engine.call("get_gdr_effective_stages")
	print("GDR_MM_VISIBLE_STAGES %s" % str(stages))
	var image4 := await _capture_after_frames(2)
	image4.save_png(_out_dir.path_join("visible_4_initial.png"))
	var pixels4 := _non_background_pixels(image4)
	_expect(pixels4 > 40, "initial_four_visible", "pixels=%d" % pixels4)

	_mm.visible_instance_count = GROWN_VISIBLE
	var image8 := await _capture_after_frames(1)
	image8.save_png(_out_dir.path_join("visible_8_grow.png"))
	var pixels8 := _non_background_pixels(image8)
	_expect(pixels8 > int(float(pixels4) * 1.6), "grow_draws_new_instances_immediately", "pixels4=%d pixels8=%d" % [pixels4, pixels8])

	_mm.visible_instance_count = INITIAL_VISIBLE
	var image4b := await _capture_after_frames(1)
	image4b.save_png(_out_dir.path_join("visible_4_shrink.png"))
	var pixels4b := _non_background_pixels(image4b)
	_expect(pixels4b < int(float(pixels8) * 0.7), "shrink_drops_removed_instances_immediately", "pixels8=%d pixels4b=%d" % [pixels8, pixels4b])

	print("GDR_MM_VISIBLE_TEST done=1 passed=%d failed=%d out=%s" % [_passed, _failed, _out_dir])
	get_tree().quit(0 if _failed == 0 else 1)
