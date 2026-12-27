## Regression reproducer for runtime MeshInstance3D resource churn under GDR and shadows.
## Exercises mesh replacement/free/recreate and node hide/show/queue_free cycles.
extends SceneTree

# Regression reproducer for runtime MeshInstance3D resource churn under
# Forward+/Vulkan with GDR and shadow passes enabled:
#   - replaces MeshInstance3D.mesh (old dynamically-created resource freed
#     immediately; exercises Dependency::deleted_notify re-entrancy),
#   - frees/removes and recreates MeshInstance3D + ArrayMesh nodes,
#   - hides/shows nodes and queue_frees/recreates nodes across frames.
# Before the fix, any of these could crash in Dependency::deleted_notify when
# deleting a tracker during the callback walk (especially with GDR enabled).
#
# Run:
#   godot --path W:\Work\Godot\animation-bench-webgpu \
#     --rendering-method forward_plus --rendering-driver vulkan \
#     --resolution 1280x720 --disable-vsync --max-fps 0 \
#     --script W:\Work\Godot\goddem\tests\gdr\resource_churn_repro.gd -- \
#     --gdr=1 --frames=80 --shot=churn.png

const BOX_COUNT := 16

var _frames_max := 80
var _shot := ""
var _frame := 0
var _cycles := 0
var _world: Node3D
var _boxes: Array[MeshInstance3D] = []
var _sat_nodes: Array[MeshInstance3D] = []
var _box_material: StandardMaterial3D


## Builds the initial scene and schedules resource-churn phases.
func _initialize() -> void:
	Engine.max_fps = 0
	for arg in OS.get_cmdline_user_args():
		if not arg.begins_with("--") or not arg.contains("="):
			continue
		var pair := arg.substr(2).split("=", true, 1)
		match pair[0]:
			"frames": _frames_max = maxi(16, int(pair[1]))
			"shot": _shot = pair[1]
			"gdr":
				if pair[1] != "0" and Engine.has_method("set_gdr_mode"):
					Engine.call("set_gdr_mode", "enabled")
	_world = Node3D.new()
	_world.name = "ChurnWorld"
	root.add_child(_world)

	var camera := Camera3D.new()
	_world.add_child(camera)
	camera.look_at_from_position(Vector3(0.0, 6.0, 10.0), Vector3.ZERO, Vector3.UP)
	camera.current = true

	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-42.0, -30.0, 0.0)
	sun.shadow_enabled = true
	_world.add_child(sun)

	var ground := MeshInstance3D.new()
	var ground_mesh := PlaneMesh.new()
	ground_mesh.size = Vector2(40.0, 40.0)
	ground.mesh = ground_mesh
	ground.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_world.add_child(ground)

	_box_material = StandardMaterial3D.new()
	_box_material.albedo_color = Color(0.85, 0.35, 0.15)
	for i in BOX_COUNT:
		_boxes.append(_make_box_mesh_node("Box_%d" % i, Vector3(float(i % 8) * 1.6 - 5.6, 0.5, float(i / 8) * 1.6 - 0.8)))
	for i in 8:
		_sat_nodes.append(_make_sat_mesh_node("Sat_%d" % i, Vector3(float(i) * 0.9 - 3.6, 0.05, -3.0)))
	print("CHURN_READY gdr=%s boxes=%d sat_nodes=%d frames=%d" % [
		str(Engine.call("get_gdr_mode")) if Engine.has_method("get_gdr_mode") else "n/a",
		_boxes.size(), _sat_nodes.size(), _frames_max,
	])


## Creates a BoxMesh MeshInstance3D at p_pos.
## @param p_name Node name.
## @param p_pos Local position.
## @return Created mesh instance.
func _make_box_mesh_node(p_name: String, p_pos: Vector3) -> MeshInstance3D:
	var mi := MeshInstance3D.new()
	mi.name = p_name
	var box := BoxMesh.new()
	box.size = Vector3(0.7, 1.0, 0.7)
	box.material = _box_material
	mi.mesh = box
	mi.position = p_pos
	_world.add_child(mi)
	return mi


## Creates a SAT-mesh-bearing MeshInstance3D at p_pos.
## @param p_name Node name.
## @param p_pos Local position.
## @return Created mesh instance.
func _make_sat_mesh_node(p_name: String, p_pos: Vector3) -> MeshInstance3D:
	var mi := MeshInstance3D.new()
	mi.name = p_name
	var mesh := ArrayMesh.new()
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	var verts := PackedVector3Array([Vector3(-0.5, 0.0, -0.5), Vector3(0.5, 0.0, -0.5), Vector3(0.5, 0.0, 0.5), Vector3(-0.5, 0.0, -0.5), Vector3(0.5, 0.0, 0.5), Vector3(-0.5, 0.0, 0.5)])
	var uvs := PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(1, 1), Vector2(0, 0), Vector2(1, 1), Vector2(0, 1)])
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mi.mesh = mesh
	mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	mi.position = p_pos
	_world.add_child(mi)
	return mi


## Advances the churn phases and triggers mesh/node recreation.
## @param _delta Frame delta.
## @return true when the repro is finished.
func _process(_delta: float) -> bool:
	_frame += 1
	if _frame % 8 == 0:
		_cycles += 1
		match _cycles % 4:
			1:
				# Replace dynamically-created BoxMeshes; old resources free immediately.
				for i in _boxes.size():
					var box := BoxMesh.new()
					box.size = Vector3(0.7, 1.0, 0.7)
					box.material = _box_material
					_boxes[i].mesh = box
			2:
				# Remove and recreate ArrayMesh nodes (mirrors SAT node churn).
				for node in _sat_nodes:
					_world.remove_child(node)
					node.free()
				_sat_nodes.clear()
				for i in 8:
					_sat_nodes.append(_make_sat_mesh_node("Sat_%d" % i, Vector3(float(i) * 0.9 - 3.6, 0.05, -3.0)))
			3:
				# Hide/show the box nodes.
				for node in _boxes:
					node.visible = not node.visible
			4:
				# Queue-free and recreate a subset of the box nodes.
				for i in 4:
					_boxes[i].queue_free()
				for i in 4:
					_boxes[i] = _make_box_mesh_node("Box_%d" % i, Vector3(float(i % 8) * 1.6 - 5.6, 0.5, float(i / 8) * 1.6 - 0.8))
	if _frame >= _frames_max:
		if _shot != "":
			var image := root.get_texture().get_image()
			if image != null:
				var err := image.save_png(_shot)
				print("CHURN_SHOT path=%s size=%dx%d err=%d" % [_shot, image.get_width(), image.get_height(), err])
		print("CHURN_DONE frames=%d cycles=%d" % [_frame, _cycles])
		quit()
	return false
