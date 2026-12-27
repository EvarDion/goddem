## Manual 100,000-avatar Bone VAT terrain benchmark (experimental prototype).
##
## Full-detail, unoptimised baseline: every avatar is submitted at its source
## mesh detail with vertex-colour PBR materials, animated props and
## terrain-conforming SAT single96 shadows. No render-distance culling and no
## LOD simplification are applied yet; the point is to measure the real cost
## before optimising (LOD extension / SAT billboarding will be later milestones).
##
## Typical manual launch (native Vulkan, gpu-lock exclusive):
##   godot --path W:\Work\Godot\animation-bench-webgpu \
##     res://bonevat/bonevat_bench_100k_terrain.tscn \
##     --rendering-method forward_plus --rendering-driver vulkan \
##     --resolution 1280x720 --disable-vsync
##
## Controls (window focus):
##   Camera: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom,
##           W/A/S/D move, Q/E/R/F orbit, Shift fast, Home reset.
##   Sun:    Left/Right yaw, Up/Down pitch, L orbit, G reset.
##   SAT:    F1 toggles LOD debug tint.
##
## Camera presets for inspection/captures: --cam_preset=home|close|low|wide
## or explicit --cam_pos=x,y,z and --cam_focus=x,y,z.
extends "res://bonevat/bonevat_bench_10k.gd"

const BENCH_100K_DEFAULT_COUNT := 100000
const FULL_DETAIL_PBR_SHADER_PATH := "res://bonevat/bonevat_multimesh_pbr.gdshader"
const FULL_DETAIL_ALPHA_SHADER_PATH := "res://bonevat/bonevat_multimesh_pbr_alpha.gdshader"
const FULL_DETAIL_ROUGHNESS := 0.85
const FULL_DETAIL_METALLIC := 0.0
const FULL_DETAIL_SPECULAR := 0.5
const FULL_DETAIL_SMOKE_ALPHA := 0.6
const CHUNK_GRID_AXIS := 16

var _chunk_axis := CHUNK_GRID_AXIS
var _vat_chunk_count := 0
var _manual_cam_pos := Vector3.INF
var _manual_cam_focus := Vector3.INF
var _manual_cam_preset := ""
var _hud_panel: ColorRect = null
var _hud_scale := 1.0
var _full_detail_skinned_parts := 0
var _full_detail_prop_parts := 0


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
	if params.has("chunk_axis"):
		_chunk_axis = clampi(int(str(params["chunk_axis"])), 1, 32)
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


## Replaces the flat prototype materials with full-detail vertex-colour PBR
## materials (opaque + transparent smoke) bound to the same VAT palette.
func _setup_vat_rendering_device() -> bool:
	if not super._setup_vat_rendering_device():
		return false
	var pbr_shader := load(FULL_DETAIL_PBR_SHADER_PATH) as Shader
	var alpha_shader := load(FULL_DETAIL_ALPHA_SHADER_PATH) as Shader
	if pbr_shader == null or alpha_shader == null:
		push_error("Missing full-detail VAT PBR shader resources")
		return false
	_vat_materials.clear()
	_vat_alpha_materials.clear()
	for slot in _vat_model_count:
		_vat_materials.append(_make_full_detail_material(pbr_shader, slot, 1.0, false))
	for slot in _vat_model_count:
		var alpha_mat := _make_full_detail_material(alpha_shader, slot, FULL_DETAIL_SMOKE_ALPHA, true)
		_vat_alpha_materials.append(alpha_mat)
		# Append so base timeline phase updates and VatMultiMesh indexing stay in sync.
		_vat_materials.append(alpha_mat)
	return true


## Creates one full-detail VAT material for p_slot using the shared palette.
func _make_full_detail_material(p_shader: Shader, p_slot: int, p_alpha: float, p_is_alpha_shader: bool) -> ShaderMaterial:
	var mat := ShaderMaterial.new()
	mat.shader = p_shader
	mat.set_shader_parameter("palette_tex", _vat_palette_view)
	mat.set_shader_parameter("phase_buckets", _vat_buckets)
	mat.set_shader_parameter("skeleton_row_base", p_slot * _vat_buckets)
	mat.set_shader_parameter("timeline_phase", 0.0)
	mat.set_shader_parameter("tint", Color(1.0, 1.0, 1.0, 1.0))
	mat.set_shader_parameter("roughness", FULL_DETAIL_ROUGHNESS)
	mat.set_shader_parameter("metallic", FULL_DETAIL_METALLIC)
	mat.set_shader_parameter("specular", FULL_DETAIL_SPECULAR)
	if p_is_alpha_shader:
		mat.set_shader_parameter("alpha", p_alpha)
	return mat


## Builds spatially chunked VAT MultiMeshes instead of one full-grid MultiMesh
## per part. Every chunk node stays visible; Godot frustum-culls chunks whose
## AABB is outside the camera, so all in-view avatars stay visible while
## off-screen geometry is not submitted. No distance culling or LOD changes.
func _create_vat_multimeshes(p_scenes: Array[PackedScene], p_grid_half_x: float, p_grid_half_z: float) -> void:
	_vat_multimesh_count = 0
	_vat_mesh_part_count = 0
	_vat_chunk_count = 0
	var chunk_w := int(ceil(float(_grid_cols) / float(_chunk_axis)))
	var chunk_h := int(ceil(float(_grid_rows) / float(_chunk_axis)))
	var chunk_cols := int(ceil(float(_grid_cols) / float(chunk_w)))
	var chunk_rows := int(ceil(float(_grid_rows) / float(chunk_h)))
	var half_cols := float(_grid_cols - 1) * 0.5
	var half_rows := float(_grid_rows - 1) * 0.5
	var y_min := (_terrain_min_height - 4.0) if _terrain_enabled else -4.0
	var y_max := (_terrain_max_height + 4.0) if _terrain_enabled else 4.0
	var model_parts: Array = []
	for slot in _vat_model_count:
		var parts: Array = []
		if slot < p_scenes.size() and p_scenes[slot] != null:
			var scene_root := p_scenes[slot].instantiate() as Node3D
			if scene_root != null:
				_collect_vat_mesh_parts(scene_root, Transform3D.IDENTITY, parts)
				scene_root.free()
		model_parts.append(parts)
	var any_part := false
	for m in model_parts.size():
		if not (model_parts[m] as Array).is_empty():
			any_part = true
			break
	if not any_part:
		return
	for slot in _vat_model_count:
		_vat_mesh_part_count += (model_parts[slot] as Array).size()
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
			var chunk_aabb := AABB(Vector3(min_x, y_min, min_z), Vector3(max_x - min_x, y_max - y_min, max_z - min_z))
			var chunk_indices: Array = []
			for slot in _vat_model_count:
				chunk_indices.append([])
			var chunk_has_instance := false
			for row in range(row0, row1):
				for col in range(col0, col1):
					var idx := row * _grid_cols + col
					if idx >= _count:
						continue
					var slot := idx % _vat_model_count
					(chunk_indices[slot] as Array).append(idx)
					chunk_has_instance = true
			if not chunk_has_instance:
				continue
			_vat_chunk_count += 1
			for slot in _vat_model_count:
				var indices: Array = chunk_indices[slot]
				if indices.is_empty():
					continue
				var parts: Array = model_parts[slot]
				for part_variant in parts:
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
						var idx := int(indices[local_j])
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
					instance.name = "VatChunk_%d_%d_M%d_%d" % [cx, cy, slot, _vat_multimesh_count]
					instance.multimesh = multimesh
					if bool(part.get("alpha", false)) and slot < _vat_alpha_materials.size():
						instance.material_override = _vat_alpha_materials[slot]
					else:
						instance.material_override = _vat_materials[slot]
					instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
					instance.custom_aabb = chunk_aabb
					instance.visible = true
					add_child(instance)
					_vat_multimeshes.append(instance)
					_vat_multimesh_count += 1
	print("BENCH_100K_CHUNKS axis=%d chunks=%d meshparts=%d multimesh_nodes=%d build_ms=%.1f" % [
		_chunk_axis, _vat_chunk_count, _vat_mesh_part_count, _vat_multimesh_count,
		float(Time.get_ticks_usec() - build_t0) / 1000.0,
	])


## Collects skinned source meshes plus full-detail rigid props (baked into
## rest-model space and rigidly bound to their attachment bone in VAT).
func _collect_vat_mesh_parts(p_node: Node, p_parent_xform: Transform3D, r_parts: Array) -> void:
	var local_xform := p_parent_xform
	if p_node is Node3D:
		local_xform = p_parent_xform * (p_node as Node3D).transform
	if p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null:
			if mesh_instance.skin != null:
				r_parts.append({"mesh": mesh_instance.mesh, "transform": local_xform})
				_full_detail_skinned_parts += 1
			else:
				_append_rigid_prop_part(mesh_instance, local_xform, r_parts)
	for child in p_node.get_children():
		_collect_vat_mesh_parts(child, local_xform, r_parts)


## Finds the nearest Skeleton3D ancestor of p_node, or null.
func _find_ancestor_skeleton(p_node: Node) -> Skeleton3D:
	var current := p_node.get_parent()
	while current != null:
		if current is Skeleton3D:
			return current as Skeleton3D
		current = current.get_parent()
	return null


## Finds the nearest BoneAttachment3D ancestor below p_skeleton, or null.
func _find_ancestor_bone_attachment(p_node: Node, p_skeleton: Skeleton3D) -> BoneAttachment3D:
	var current := p_node.get_parent()
	while current != null and current != p_skeleton:
		if current is BoneAttachment3D:
			return current as BoneAttachment3D
		current = current.get_parent()
	return null


## Accumulates Node3D transforms from p_node up to (excluding) p_ancestor.
func _local_transform_to_ancestor(p_node: Node, p_ancestor: Node) -> Transform3D:
	var xform := Transform3D.IDENTITY
	var current: Node = p_node
	while current != null and current != p_ancestor:
		if current is Node3D:
			xform = (current as Node3D).transform * xform
		current = current.get_parent()
	return xform


## Returns true when the source material needs alpha blending (e.g. censer smoke).
func _mesh_uses_alpha_material(p_mesh: Mesh) -> bool:
	var material := p_mesh.surface_get_material(0) as BaseMaterial3D
	if material == null:
		return false
	return material.transparency != BaseMaterial3D.TRANSPARENCY_DISABLED or material.albedo_color.a < 0.999


## Converts a rigid prop mesh to rest-model space with one bone weight so the
## standard VAT skinning shader animates it with its attachment bone.
func _bake_rigid_prop_mesh(p_mesh: Mesh, p_rest_xform: Transform3D, p_bone_idx: int) -> ArrayMesh:
	if p_mesh == null:
		return null
	var baked := ArrayMesh.new()
	var normal_basis := p_rest_xform.basis.inverse().transposed()
	for surface in p_mesh.get_surface_count():
		var arrays := p_mesh.surface_get_arrays(surface)
		if arrays.is_empty():
			continue
		var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		for i in vertices.size():
			vertices[i] = p_rest_xform * vertices[i]
		arrays[Mesh.ARRAY_VERTEX] = vertices
		if arrays[Mesh.ARRAY_NORMAL] != null:
			var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
			for i in normals.size():
				normals[i] = (normal_basis * normals[i]).normalized()
			arrays[Mesh.ARRAY_NORMAL] = normals
		if arrays[Mesh.ARRAY_TANGENT] != null:
			var tangents: PackedFloat32Array = arrays[Mesh.ARRAY_TANGENT]
			for i in range(0, tangents.size(), 4):
				var tangent := Vector3(tangents[i], tangents[i + 1], tangents[i + 2])
				tangent = (p_rest_xform.basis * tangent).normalized()
				tangents[i] = tangent.x
				tangents[i + 1] = tangent.y
				tangents[i + 2] = tangent.z
			arrays[Mesh.ARRAY_TANGENT] = tangents
		var vertex_count := vertices.size()
		var bones := PackedInt32Array()
		bones.resize(vertex_count * 4)
		var weights := PackedFloat32Array()
		weights.resize(vertex_count * 4)
		for i in vertex_count:
			var base := i * 4
			bones[base] = p_bone_idx
			weights[base] = 1.0
		arrays[Mesh.ARRAY_BONES] = bones
		arrays[Mesh.ARRAY_WEIGHTS] = weights
		baked.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return baked


## Appends one rigid prop part bound to its BoneAttachment3D bone in rest space.
func _append_rigid_prop_part(p_mesh_instance: MeshInstance3D, p_mesh_root_xform: Transform3D, r_parts: Array) -> void:
	var skeleton := _find_ancestor_skeleton(p_mesh_instance)
	if skeleton == null:
		return
	var attachment := _find_ancestor_bone_attachment(p_mesh_instance, skeleton)
	if attachment == null:
		return
	var bone_idx := skeleton.find_bone(attachment.bone_name)
	if bone_idx < 0:
		return
	var local_xform := _local_transform_to_ancestor(p_mesh_instance, skeleton)
	var rest_xform := skeleton.get_bone_global_rest(bone_idx) * local_xform
	var baked_mesh := _bake_rigid_prop_mesh(p_mesh_instance.mesh, rest_xform, bone_idx)
	if baked_mesh == null:
		return
	var skeleton_model_xform := p_mesh_root_xform * local_xform.affine_inverse()
	r_parts.append({
		"mesh": baked_mesh,
		"transform": skeleton_model_xform,
		"alpha": _mesh_uses_alpha_material(p_mesh_instance.mesh),
	})
	_full_detail_prop_parts += 1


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


## Creates a compact high-contrast HUD panel sized for manual 100K inspection.
func _create_hud_label() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	var viewport_height := maxf(get_viewport().get_visible_rect().size.y, 720.0)
	_hud_scale = clampf(viewport_height / 720.0, 1.0, 3.0)
	_hud_panel = ColorRect.new()
	_hud_panel.color = Color(0.02, 0.025, 0.035, 0.62)
	_hud_panel.position = Vector2(12.0, 10.0) * _hud_scale
	_hud_panel.size = Vector2(1040.0, 220.0) * _hud_scale
	_hud_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hud_panel.visible = _hud_visible
	layer.add_child(_hud_panel)
	_label = Label.new()
	_label.position = Vector2(24.0, 18.0) * _hud_scale
	_label.size = Vector2(1016.0, 0.0) * _hud_scale
	_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_label.add_theme_font_size_override("font_size", int(round(16.0 * _hud_scale)))
	_label.add_theme_color_override("font_color", Color(0.94, 0.96, 1.0))
	_label.add_theme_color_override("font_outline_color", Color(0.0, 0.0, 0.0, 0.95))
	_label.add_theme_constant_override("outline_size", int(round(3.0 * _hud_scale)))
	layer.add_child(_label)
	_label.visible = _hud_visible
	_refresh_label()


## Suppresses the base SAT slider debug panel; the compact 100K HUD shows SAT state.
func _sat_build_hud() -> void:
	pass


## Rebuilds the compact full-detail manual HUD from live benchmark/VAT/SAT state.
func _refresh_label() -> void:
	if _label == null:
		return
	var lines: Array[String] = []
	var vp_size := get_viewport().get_visible_rect().size
	lines.append("%d-avatar Bone VAT terrain benchmark (full detail) - %dx%d" % [_count, int(vp_size.x), int(vp_size.y)])
	lines.append("LIVE FPS: %.2f   frame: %.2f ms   (0.5 s wall-clock window)" % [_hud_fps, _hud_frame_ms])
	lines.append("avatars: %d / %d rendered in full detail (all in view; no render cull)" % [_count, _count])
	lines.append("parts: %d skinned + %d props | %d chunk MultiMeshes (axis %d, frustum-culled), vertex-colour PBR" % [
		_full_detail_skinned_parts, _full_detail_prop_parts, _vat_multimesh_count, _chunk_axis,
	])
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
	lines.append("sun: Left/Right yaw | Up/Down pitch | L orbit | G reset | F1 SAT debug tint")
	lines.append("SAT tint legend (F1): L0 black | L1 red | L2 green | L3 blue (tiers 6/18/45 m)")
	if not _result_summary.is_empty():
		lines.append(_result_summary)
	_label.text = "\n".join(lines)
	if _hud_panel != null:
		_hud_panel.size.y = minf(440.0 * _hud_scale, (20.0 + float(lines.size()) * 22.0) * _hud_scale)


## Prints 100K terrain/full-detail setup details after the base ready summary.
func _print_ready_summary(p_model_slots: int) -> void:
	super._print_ready_summary(p_model_slots)
	if not _terrain_enabled:
		return
	print("BENCH_100K_TERRAIN_READY count=%d cols=%d rows=%d grid_extent=%.2f terrain_size=%.2f res=%d cell=%.3f amp=%.2f y=(%.2f..%.2f) shadow=terrain_sat" % [
		_count, _grid_cols, _grid_rows, _grid_max_dim, _terrain_size, _terrain_resolution,
		_terrain_cell, _terrain_height_amplitude, _terrain_min_height, _terrain_max_height,
	])
	print("BENCH_100K_FULL_DETAIL mode=full_detail materials=vertex_color_pbr+props parts=%d skinned=%d props=%d chunks=%d multimeshes=%d chunk_axis=%d render_cull=off" % [
		_vat_mesh_part_count, _full_detail_skinned_parts, _full_detail_prop_parts, _vat_chunk_count, _vat_multimesh_count, _chunk_axis,
	])


## Clears appended alpha material references after base shutdown cleanup.
func _exit_tree() -> void:
	super._exit_tree()
	_vat_alpha_materials.clear()
