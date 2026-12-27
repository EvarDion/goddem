## Manual 100,000-avatar VAT terrain benchmark (experimental prototype).
##
## Separate from the 100..10K benchmark sweep. Defaults to 100,000 avatars on
## the benchmark's procedural irregular terrain with VAT MultiMesh skinning and
## terrain-conforming SAT single96 shadows, leaving the window open for
## interactive camera/sun inspection.
##
## Typical manual launch (native Vulkan, gpu-lock exclusive):
##   godot --path W:\Work\Godot\animation-bench-webgpu \
##     res://bonevat/bonevat_bench_100k_terrain.tscn \
##     --rendering-method forward_plus --rendering-driver vulkan \
##     --resolution 1280x720 --disable-vsync
##
## Controls (window focus):
##   Camera: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom,
##           W/A/S/D move, Q/E rotate, R/F elevation, Shift fast, Home reset.
##   Sun:    Left/Right yaw, Up/Down pitch, L orbit, G reset.
##   SAT:    F1 toggles LOD debug tint.
##   Cull:   C toggles adaptive close-up render distance culling. Overview
##           (camera >= 0.64 * grid extent from focus) always draws all 100,000
##           avatars; closer inspection views keep only avatars (and terrain
##           SAT shadows) within max(45 m, 1.35 * camera-focus distance) of the
##           camera so dense-crowd overdraw stays interactive. HUD reports the
##           active radius and visible count; press C for raw full-crowd frame
##           rate at any zoom. Start with --render_cull=0 to disable by default,
##           or --cull_radius=<m> to force a fixed radius (0 = auto).
##
## Any base benchmark option can still override the defaults, e.g.
## --count=100000 --terrain=1 --clip=Walk --models=4 --vat_buckets=64
## --sample_seconds=5 --quit=1 --shot=path.png for automated captures.
extends "res://bonevat/bonevat_bench_10k.gd"

const BENCH_100K_DEFAULT_COUNT := 100000
const BENCH_100K_CULL_MIN_RADIUS := 45.0
const BENCH_100K_CULL_DISTANCE_FACTOR := 1.35
const BENCH_100K_CULL_OVERVIEW_FACTOR := 0.64
const BENCH_100K_CULL_COUNT_INTERVAL_USEC := 250000
const BENCH_100K_CHUNK_AXIS := 8

var _manual_cam_pos := Vector3.INF
var _manual_cam_focus := Vector3.INF
var _manual_cam_preset := ""
var _manual_render_cull := true
var _manual_cull_radius_override := -1.0
var _render_cull_radius := 0.0
var _render_cull_applied_radius := -1.0
var _render_cull_visible := 0
var _render_cull_count_usec := 0
var _render_cull_toggled_count := 0
var _vat_chunks: Array = []
var _vat_chunks_active := false
var _hud_panel: ColorRect = null


## Parses a comma-separated x,y,z vector option into a Vector3, or returns fallback.
func _parse_vec3_option(p_text: String, p_fallback: Vector3) -> Vector3:
	var parts := p_text.split(",")
	if parts.size() != 3:
		push_error("Invalid x,y,z option: %s" % p_text)
		return p_fallback
	return Vector3(float(parts[0]), float(parts[1]), float(parts[2]))


## Applies 100K terrain manual-test defaults before super parses base options.
func _parse_options() -> void:
	var params: Dictionary = _collect_options()
	if params.has("cam_pos"):
		_manual_cam_pos = _parse_vec3_option(str(params["cam_pos"]), Vector3.INF)
	if params.has("cam_focus"):
		_manual_cam_focus = _parse_vec3_option(str(params["cam_focus"]), Vector3.INF)
	if params.has("cam_preset"):
		_manual_cam_preset = str(params["cam_preset"]).to_lower()
	if params.has("render_cull"):
		_manual_render_cull = str(params["render_cull"]) != "0"
	if params.has("cull_radius"):
		_manual_cull_radius_override = maxf(0.0, float(str(params["cull_radius"])))
	if not params.has("count"):
		_count = BENCH_100K_DEFAULT_COUNT
	if not params.has("terrain"):
		_terrain_enabled = true
	if not params.has("shadows"):
		_shadows = true
	if not params.has("sat"):
		_sat = true
	if not params.has("sat_rep"):
		_sat_rep = "sdf"
	if not params.has("sat_dir"):
		_sat_dir = "res://sat/single96"
	if not params.has("sat_shadow_map") and not params.has("sat_lod_atlas_map"):
		_sat_shadow_map_arg = PackedInt32Array([0, 0, 0, 0])
		_sat_shadow_map_given = true
	if not params.has("anim"):
		_animate = true
	if not params.has("hud"):
		_hud_visible = true
	super._parse_options()
	if _count > 30000 and _use_models < 4:
		push_warning("100K terrain SAT slot-state texture requires models=4; overriding models=%d to 4" % _use_models)
		_use_models = 4


## Creates a compact high-contrast HUD panel sized for manual 100K inspection.
func _create_hud_label() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	_hud_panel = ColorRect.new()
	_hud_panel.color = Color(0.02, 0.025, 0.035, 0.62)
	_hud_panel.position = Vector2(12.0, 10.0)
	_hud_panel.size = Vector2(1040.0, 220.0)
	_hud_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	layer.add_child(_hud_panel)
	_label = Label.new()
	_label.position = Vector2(24.0, 18.0)
	_label.size = Vector2(1016.0, 0.0)
	_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_label.add_theme_font_size_override("font_size", 16)
	_label.add_theme_color_override("font_color", Color(0.94, 0.96, 1.0))
	_label.add_theme_color_override("font_outline_color", Color(0.0, 0.0, 0.0, 0.95))
	_label.add_theme_constant_override("outline_size", 3)
	layer.add_child(_label)
	_label.visible = _hud_visible
	_refresh_label()


## Builds the base camera, then applies optional manual-test framing/presets.
func _build_camera() -> void:
	super._build_camera()
	if _flyby_camera != null:
		_flyby_camera.far = 10000.0
	var focus := _manual_cam_focus
	var pos := _manual_cam_pos
	if focus == Vector3.INF or pos == Vector3.INF:
		var preset_focus := Vector3(0.0, _terrain_height_at(0.0, 0.0) + 0.8, 0.0)
		match _manual_cam_preset:
			"close":
				focus = preset_focus
				pos = focus + Vector3(8.0, 6.5, 13.0)
			"low":
				focus = preset_focus + Vector3(0.0, 0.2, 0.0)
				pos = focus + Vector3(5.0, 2.6, 11.0)
			"wide":
				focus = preset_focus
				pos = focus + Vector3(80.0, 60.0, 120.0)
	if focus == Vector3.INF or pos == Vector3.INF:
		return
	_flyby_camera.look_at_from_position(pos, focus, Vector3.UP)
	_flyby_home_transform = _flyby_camera.transform
	_cam_focus = focus
	_cam_home_focus = focus
	_cam_home_transform = _flyby_home_transform
	print("BENCH_100K_CAMERA pos=(%.2f,%.2f,%.2f) focus=(%.2f,%.2f,%.2f) preset=%s" % [
		pos.x, pos.y, pos.z, focus.x, focus.y, focus.z, _manual_cam_preset,
	])


## Spawns base VAT MultiMeshes, then builds spatial chunk MultiMeshes for close-up culling.
func _spawn_avatars(p_scenes: Array[PackedScene], p_model_slots: int) -> void:
	super._spawn_avatars(p_scenes, p_model_slots)
	_build_vat_chunks(p_scenes)


## Builds spatially chunked duplicate MultiMeshes used only for close-up LOD culling.
func _build_vat_chunks(p_scenes: Array[PackedScene]) -> void:
	_vat_chunks.clear()
	if _vat_plain_mm:
		return
	var chunk_w := int(ceil(float(_grid_cols) / float(BENCH_100K_CHUNK_AXIS)))
	var chunk_h := int(ceil(float(_grid_rows) / float(BENCH_100K_CHUNK_AXIS)))
	var chunk_cols := int(ceil(float(_grid_cols) / float(chunk_w)))
	var chunk_rows := int(ceil(float(_grid_rows) / float(chunk_h)))
	var half_cols := float(_grid_cols - 1) * 0.5
	var half_rows := float(_grid_rows - 1) * 0.5
	var y_min := (_terrain_min_height - 4.0) if _terrain_enabled else -4.0
	var y_max := (_terrain_max_height + 4.0) if _terrain_enabled else 4.0
	var model_part_lists: Array = []
	for slot in _vat_model_count:
		var parts: Array = []
		if slot < p_scenes.size() and p_scenes[slot] != null:
			var scene_root := p_scenes[slot].instantiate() as Node3D
			if scene_root != null:
				_collect_vat_mesh_parts(scene_root, Transform3D.IDENTITY, parts)
				scene_root.free()
		model_part_lists.append(parts)
	var build_t0 := Time.get_ticks_usec()
	for cy in chunk_rows:
		for cx in chunk_cols:
			var col0 := cx * chunk_w
			var col1 := mini(col0 + chunk_w, _grid_cols)
			var row0 := cy * chunk_h
			var row1 := mini(row0 + chunk_h, _grid_rows)
			if col0 >= _grid_cols or row0 >= _grid_rows:
				continue
			var min_x := (float(col0) - half_cols) * GRID_SPACING - 3.0
			var max_x := (float(col1 - 1) - half_cols) * GRID_SPACING + 3.0
			var min_z := (float(row0) - half_rows) * GRID_SPACING - 3.0
			var max_z := (float(row1 - 1) - half_rows) * GRID_SPACING + 3.0
			var chunk_nodes: Array = []
			var chunk_avatars := 0
			for slot in _vat_model_count:
				var indices := PackedInt32Array()
				for row in range(row0, row1):
					for col in range(col0, col1):
						var idx := row * _grid_cols + col
						if idx >= _count or (idx % _vat_model_count) != slot:
							continue
						indices.append(idx)
				if indices.is_empty():
					continue
				chunk_avatars += indices.size()
				for part_variant in (model_part_lists[slot] as Array):
					var part: Dictionary = part_variant
					var part_mesh := part.get("mesh") as Mesh
					var part_xform := part.get("transform") as Transform3D
					if part_mesh == null:
						continue
					var multimesh := MultiMesh.new()
					multimesh.transform_format = MultiMesh.TRANSFORM_3D
					multimesh.use_custom_data = true
					multimesh.mesh = part_mesh
					multimesh.instance_count = indices.size()
					for local_j in indices.size():
						var idx := indices[local_j]
						var col := idx % _grid_cols
						var row := idx / _grid_cols
						var ax := (float(col) - half_cols) * GRID_SPACING
						var az := (float(row) - half_rows) * GRID_SPACING
						var base_yaw := deg_to_rad(_avatar_yaw_deg + float(idx) * _avatar_yaw_step_deg)
						if absf(_avatar_spin_deg_s) > 0.0001:
							base_yaw = 0.0
						var ay := _terrain_height_at(ax, az) if _terrain_enabled else 0.0
						var avatar_xform := Transform3D(Basis(Vector3.UP, base_yaw), Vector3(ax, ay, az))
						multimesh.set_instance_transform(local_j, avatar_xform * part_xform)
						multimesh.set_instance_custom_data(local_j, Color(_vat_instance_phase_offset(idx), 0.0, 0.0, 0.0))
					var instance := MultiMeshInstance3D.new()
					instance.name = "VatChunk_%d_%d_%d_%d" % [cx, cy, slot, chunk_nodes.size()]
					instance.multimesh = multimesh
					instance.material_override = _vat_materials[slot]
					instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
					instance.custom_aabb = AABB(Vector3(min_x, y_min, min_z), Vector3(max_x - min_x, y_max - y_min, max_z - min_z))
					instance.visible = false
					add_child(instance)
					chunk_nodes.append(instance)
			if not chunk_nodes.is_empty():
				_vat_chunks.append({
					"min_x": min_x, "max_x": max_x, "min_z": min_z, "max_z": max_z,
					"nodes": chunk_nodes, "avatars": chunk_avatars, "visible": false,
				})
	print("BENCH_100K_CHUNKS count=%d nodes=%d build_ms=%.1f" % [_vat_chunks.size(), _count_vat_chunk_nodes(), float(Time.get_ticks_usec() - build_t0) / 1000.0])


## Returns the total number of MultiMeshInstance3D nodes across all VAT chunks.
func _count_vat_chunk_nodes() -> int:
	var total := 0
	for chunk in _vat_chunks:
		total += (chunk["nodes"] as Array).size()
	return total


## Shows either full merged MultiMeshes or the nearby spatial chunks for p_radius.
func _set_vat_chunk_visibility(p_radius: float, p_cam_pos: Vector3) -> void:
	var use_chunks := p_radius > 0.0 and not _vat_chunks.is_empty()
	if _vat_chunks_active != use_chunks:
		_vat_chunks_active = use_chunks
		for node in _vat_multimeshes:
			if is_instance_valid(node):
				node.visible = not use_chunks
		if not use_chunks:
			for chunk in _vat_chunks:
				if bool(chunk["visible"]):
					chunk["visible"] = false
					for node in (chunk["nodes"] as Array):
						(node as Node3D).visible = false
		print("BENCH_100K_LOD mode=%s" % ("chunked" if use_chunks else "full"))
	if not use_chunks:
		return
	var cx := p_cam_pos.x
	var cz := p_cam_pos.z
	var r2 := p_radius * p_radius
	for chunk in _vat_chunks:
		var dx := maxf(maxf(float(chunk["min_x"]) - cx, 0.0), cx - float(chunk["max_x"]))
		var dz := maxf(maxf(float(chunk["min_z"]) - cz, 0.0), cz - float(chunk["max_z"]))
		var should_show := dx * dx + dz * dz <= r2
		if should_show == bool(chunk["visible"]):
			continue
		chunk["visible"] = should_show
		for node in (chunk["nodes"] as Array):
			(node as Node3D).visible = should_show


## Counts grid avatars within p_radius (XZ) of p_center using the benchmark grid layout.
func _count_avatars_in_xz_radius(p_center: Vector2, p_radius: float) -> int:
	if p_radius <= 0.0:
		return _count
	var radius_sq := p_radius * p_radius
	var half_cols := float(_grid_cols - 1) * 0.5
	var half_rows := float(_grid_rows - 1) * 0.5
	var visible := 0
	for row in _grid_rows:
		var dz := (float(row) - half_rows) * GRID_SPACING - p_center.y
		var dz_sq := dz * dz
		if dz_sq > radius_sq:
			continue
		for col in _grid_cols:
			var idx := row * _grid_cols + col
			if idx >= _count:
				break
			var dx := (float(col) - half_cols) * GRID_SPACING - p_center.x
			if dx * dx + dz_sq <= radius_sq:
				visible += 1
	return visible


## Computes the adaptive close-up cull radius and applies it to VAT/SAT materials.
func _update_render_cull() -> void:
	var radius := 0.0
	var cam_pos := Vector3.ZERO
	if _flyby_camera != null:
		cam_pos = _flyby_camera.global_position
	if _manual_render_cull and _flyby_camera != null and _terrain_enabled and not _vat_chunks.is_empty():
		var focus_dist := cam_pos.distance_to(_cam_focus)
		var overview_dist := _grid_max_dim * BENCH_100K_CULL_OVERVIEW_FACTOR
		if focus_dist < overview_dist:
			radius = _manual_cull_radius_override if _manual_cull_radius_override > 0.0 else maxf(BENCH_100K_CULL_MIN_RADIUS, focus_dist * BENCH_100K_CULL_DISTANCE_FACTOR)
	_set_vat_chunk_visibility(radius, cam_pos)
	if absf(radius - _render_cull_radius) > 0.001:
		_render_cull_radius = radius
		_render_cull_applied_radius = -1.0
	if _render_cull_applied_radius != radius:
		_render_cull_applied_radius = radius
		for mat in _vat_materials:
			mat.set_shader_parameter("render_cull_radius", radius)
		if _sat and _terrain_enabled and _sat_rep != "bc4" and _sat_rep != "vector":
			for mat in _sat_materials:
				mat.set_shader_parameter("render_cull_radius", radius)
		print("BENCH_100K_CULL radius=%.1f active=%d" % [radius, 1 if radius > 0.0 else 0])
	var now := Time.get_ticks_usec()
	if now - _render_cull_count_usec < BENCH_100K_CULL_COUNT_INTERVAL_USEC:
		return
	_render_cull_count_usec = now
	if radius <= 0.0:
		_render_cull_visible = _count
		return
	_render_cull_visible = _count_avatars_in_xz_radius(Vector2(cam_pos.x, cam_pos.z), radius)


## Toggles adaptive close-up culling with the C key while keeping base controls.
func _handle_key_event(p_key: InputEventKey) -> bool:
	var code := p_key.keycode
	if code == 0:
		code = p_key.physical_keycode
	if code == KEY_C and p_key.pressed and not p_key.echo:
		_manual_render_cull = not _manual_render_cull
		_render_cull_toggled_count += 1
		_render_cull_applied_radius = -1.0
		return true
	return super._handle_key_event(p_key)


## Keeps the VAT clock running after the initial sample report in manual mode.
func _vat_advance_clock() -> void:
	if _auto_quit:
		super._vat_advance_clock()
		return
	var now := Time.get_ticks_usec()
	var dt := 0.0 if _vat_last_usec == 0 else float(now - _vat_last_usec) / 1000000.0
	_vat_last_usec = now
	if not _animate:
		return
	_vat_phase = fposmod(_vat_phase + dt * _anim_speed / maxf(_vat_duration, 0.001), 1.0)


## Runs base frame processing, then refreshes adaptive close-up culling.
func _process(p_delta: float) -> void:
	super._process(p_delta)
	_update_render_cull()


## Applies base interactive controls, then keeps the camera above the terrain.
func _update_interactive(p_dt: float) -> void:
	super._update_interactive(p_dt)
	if _flyby or _flyby_camera == null or not _terrain_enabled:
		return
	var cam := _flyby_camera
	var pos := cam.global_position
	var min_y := _terrain_height_at(pos.x, pos.z) + 0.75
	if pos.y >= min_y:
		return
	pos.y = min_y
	cam.global_position = pos
	if cam.global_position.distance_to(_cam_focus) > 0.01:
		cam.look_at(_cam_focus, Vector3.UP)


## Rebuilds the compact manual-test HUD from live benchmark/VAT/SAT/cull state.
func _refresh_label() -> void:
	if _label == null:
		return
	var lines: Array[String] = []
	lines.append("%d-avatar Bone VAT terrain benchmark" % _count)
	lines.append("LIVE FPS: %.2f   frame: %.2f ms   (0.5 s wall-clock window)" % [_hud_fps, _hud_frame_ms])
	if _render_cull_radius > 0.0:
		lines.append("visible: %d / %d   close-up cull radius %.0f m (LOD; FPS is culled)   [C: toggle]" % [
			_render_cull_visible, _count, _render_cull_radius,
		])
	elif _manual_render_cull:
		lines.append("visible: %d / %d   full crowd (raw FPS)   [C: close-up LOD]" % [_count, _count])
	else:
		lines.append("visible: %d / %d   render cull disabled (raw FPS)   [C: enable LOD]" % [_count, _count])
	lines.append("terrain: %.0f m, %d cells, amp %.2f m  |  clip: %s  anim: %s  VAT buckets: %d" % [
		_terrain_size, _terrain_resolution, _terrain_height_amplitude, _clip,
		"on" if _animate else "paused", _vat_buckets,
	])
	var draws := int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME))
	lines.append("SAT terrain shadows: %s   shadows: %s   draws: %d   VAT dispatch: %.3f ms" % [
		"frozen" if (_sat and _sat_freeze) else ("on" if _sat else "off"),
		"on" if _shadows else "off", draws, float(_vat_dispatch_usec) / 1000.0,
	])
	lines.append("engine VRAM peak: %.0f MB   static peak: %.0f MB   frames: %d" % [
		_mb(_mem_peak_vram_used), _mb(_mem_peak_static_used), _hud_total_frames,
	])
	lines.append("camera: drag orbit | MMB/Shift+RMB pan | wheel zoom | WASD move | Q/E/R/F orbit | Home reset")
	lines.append("sun: Left/Right yaw | Up/Down pitch | L orbit | G reset | F1 SAT tint")
	if not _result_summary.is_empty():
		lines.append(_result_summary)
	_label.text = "\n".join(lines)
	if _hud_panel != null:
		_hud_panel.size.y = minf(420.0, 20.0 + float(lines.size()) * 22.0)


## Suppresses the base SAT slider debug panel; the compact 100K HUD shows SAT state.
func _sat_build_hud() -> void:
	pass


## Prints 100K terrain setup details after the base ready summary.
func _print_ready_summary(p_model_slots: int) -> void:
	super._print_ready_summary(p_model_slots)
	if not _terrain_enabled:
		return
	print("BENCH_100K_TERRAIN_READY count=%d cols=%d rows=%d grid_extent=%.2f terrain_size=%.2f res=%d cell=%.3f amp=%.2f y=(%.2f..%.2f) shadow=terrain_sat" % [
		_count, _grid_cols, _grid_rows, _grid_max_dim, _terrain_size, _terrain_resolution,
		_terrain_cell, _terrain_height_amplitude, _terrain_min_height, _terrain_max_height,
	])
