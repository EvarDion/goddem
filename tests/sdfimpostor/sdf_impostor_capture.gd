extends Node3D

## Captures orthographic yaw/elevation reference frames for the standalone
## SDF impostor baker. Run with the project and:
##   -- --out=<absolute dir> [--frames=16] [--clip=Walk] [--pose=0.25]
##      [--model=res://assets/avatars/<name>.glb]

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const CAPTURE_SIZE := Vector2i(576, 768)
const WORLD_WIDTH := 2.175
const WORLD_HEIGHT := 2.9
const CAPTURE_CENTER := Vector3(0.0, 0.7, 0.0)
const VIEWS := 8
const BAND_REPS_DEG := [0.0, 45.0]
const DEFAULT_CLIP := "Walk"
const DEFAULT_POSE_TIME := 0.25


func _ready() -> void:
	_run.call_deferred()


func _run() -> void:
	var out_dir := _parse_arg("--out=", "W:/Work/Godot/.tmp/sdfimpostor/captures")
	var frames := int(_parse_arg("--frames=", "1"))
	var clip_name := _parse_arg("--clip=", DEFAULT_CLIP)
	var pose_time := float(_parse_arg("--pose=", str(DEFAULT_POSE_TIME)))
	var model_path := _parse_arg("--model=", MODEL_PATH)
	if frames < 1:
		push_error("SDF_CAPTURE_FAILED invalid frames")
		get_tree().quit(1)
		return

	var make_error := DirAccess.make_dir_recursive_absolute(out_dir)
	if make_error != OK:
		push_error("SDF_CAPTURE_FAILED cannot create output dir: %s" % out_dir)
		get_tree().quit(1)
		return

	var packed := load(model_path) as PackedScene
	if packed == null:
		push_error("SDF_CAPTURE_FAILED cannot load %s" % model_path)
		get_tree().quit(1)
		return
	var instance := packed.instantiate() as Node3D
	if instance == null:
		push_error("SDF_CAPTURE_FAILED cannot instantiate %s" % model_path)
		get_tree().quit(1)
		return

	var viewport := SubViewport.new()
	viewport.size = CAPTURE_SIZE
	viewport.transparent_bg = true
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.msaa_3d = Viewport.MSAA_4X
	add_child(viewport)
	viewport.add_child(instance)

	_setup_fixed_colour_materials(instance)
	var pose_data := _setup_pose(instance, clip_name)
	var players: Array = pose_data["players"]
	var duration: float = pose_data["duration"]
	if players.is_empty():
		push_error("SDF_CAPTURE_FAILED no AnimationPlayer with clip %s" % clip_name)
		get_tree().quit(1)
		return

	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = WORLD_HEIGHT
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	camera.near = 0.05
	camera.far = 100.0
	viewport.add_child(camera)
	camera.current = true

	await get_tree().process_frame
	await RenderingServer.frame_post_draw

	var captured := 0
	for frame in range(frames):
		var time := pose_time if frames == 1 else duration * float(frame) / float(frames)
		_seek_pose(players, time)
		await get_tree().process_frame
		for band_index in range(BAND_REPS_DEG.size()):
			var elevation := deg_to_rad(float(BAND_REPS_DEG[band_index]))
			for view_index in range(VIEWS):
				var yaw := TAU * float(view_index) / float(VIEWS)
				var direction := Vector3(sin(yaw) * cos(elevation), sin(elevation), cos(yaw) * cos(elevation))
				camera.position = CAPTURE_CENTER + direction * 20.0
				camera.look_at(CAPTURE_CENTER, Vector3.UP)
				await get_tree().process_frame
				await RenderingServer.frame_post_draw
				var image := viewport.get_texture().get_image()
				if image == null:
					push_error("SDF_CAPTURE_FAILED viewport image unavailable")
					get_tree().quit(1)
					return
				var file_name := "band%d_view%d.png" % [band_index, view_index]
				if frames > 1:
					file_name = "band%d_view%d_frame%d.png" % [band_index, view_index, frame]
				var path := out_dir.path_join(file_name)
				var save_error := image.save_png(path)
				if save_error != OK:
					push_error("SDF_CAPTURE_FAILED save %s error %d" % [path, save_error])
					get_tree().quit(1)
					return
				captured += 1
	print("SDF_IMPOSTOR_CAPTURE_DONE frames=%d size=%s clip=%s duration=%.4f model=%s out=%s" % [captured, str(CAPTURE_SIZE), clip_name, duration, model_path, out_dir])
	get_tree().quit(0)


func _parse_arg(prefix: String, default_value: String) -> String:
	for argument in OS.get_cmdline_user_args():
		if argument.begins_with(prefix):
			return argument.trim_prefix(prefix)
	return default_value


func _setup_fixed_colour_materials(node: Node) -> void:
	for child in node.get_children():
		_setup_fixed_colour_materials(child)
	if not node is MeshInstance3D:
		return
	var mesh_instance := node as MeshInstance3D
	if "smoke" in String(mesh_instance.name).to_lower():
		mesh_instance.visible = false
		return
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	material.vertex_color_use_as_albedo = true
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	material.albedo_color = Color(1.0, 1.0, 1.0, 1.0)
	mesh_instance.material_override = material


func _setup_pose(node: Node, clip_name: String) -> Dictionary:
	var all_players: Array[AnimationPlayer] = []
	_collect_players(node, all_players)
	var players: Array = []
	var duration := 1.0
	for player in all_players:
		if not player.has_animation(clip_name):
			continue
		player.play(clip_name)
		player.pause()
		players.append(player)
		duration = player.get_animation(clip_name).length
	print("SDF_IMPOSTOR_CAPTURE_POSE players=%d posed=%d clip=%s duration=%.4f" % [all_players.size(), players.size(), clip_name, duration])
	return {"players": players, "duration": duration}


func _seek_pose(players: Array, time: float) -> void:
	for player in players:
		(player as AnimationPlayer).seek(time, true)


func _collect_players(node: Node, result: Array[AnimationPlayer]) -> void:
	for child in node.get_children():
		_collect_players(child, result)
	if node is AnimationPlayer:
		result.append(node as AnimationPlayer)
