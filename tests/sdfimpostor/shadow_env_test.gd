extends Node3D

## Engine linked-light and terrain-receiver validation for MultiMeshAnimator3D.

var _mma: MultiMeshAnimator3D
var _sun: DirectionalLight3D
var _terrain: MeshInstance3D
var _failed := 0
var _passed := 0


func _ready() -> void:
	_run.call_deferred()


func _expect(p_condition: bool, p_label: String, p_detail: String = "") -> void:
	if p_condition:
		_passed += 1
		print("SHADOW_ENV_TEST_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("SHADOW_ENV_TEST_FAIL %s %s" % [p_label, p_detail])


func _terrain_height(p_x: float, p_z: float) -> float:
	return 0.1 * p_x + 0.05 * p_z + 1.0


func _ridge_height(p_x: float, p_z: float) -> float:
	return 0.8 * sin(p_x * 0.9) * cos(p_z * 1.1) + 0.25 * p_x * p_z


func _build_grid_mesh(p_cells: int, p_size: float, p_height: Callable) -> ArrayMesh:
	var side := p_cells + 1
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	for iz in side:
		for ix in side:
			var x := -p_size * 0.5 + p_size * float(ix) / float(p_cells)
			var z := -p_size * 0.5 + p_size * float(iz) / float(p_cells)
			vertices.append(Vector3(x, float(p_height.call(x, z)), z))
			uvs.append(Vector2(float(ix) / float(p_cells), float(iz) / float(p_cells)))
	for iz in p_cells:
		for ix in p_cells:
			var v00 := iz * side + ix
			var v10 := v00 + 1
			var v01 := v00 + side
			var v11 := v01 + 1
			indices.append(v00)
			indices.append(v01)
			indices.append(v11)
			indices.append(v00)
			indices.append(v11)
			indices.append(v10)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func _build_terrain_mesh() -> ArrayMesh:
	return _build_grid_mesh(8, 20.0, Callable(self, "_terrain_height"))


func _ridge_triangle_height(p_local_x: float, p_local_z: float) -> float:
	var cells := 4
	var size := 16.0
	var cell := size / float(cells)
	var gx := clampf((p_local_x + size * 0.5) / cell, 0.0, float(cells))
	var gz := clampf((p_local_z + size * 0.5) / cell, 0.0, float(cells))
	var x0 := mini(int(floor(gx)), cells - 1)
	var z0 := mini(int(floor(gz)), cells - 1)
	var tx := gx - float(x0)
	var tz := gz - float(z0)
	var ax := -size * 0.5 + float(x0) * cell
	var az := -size * 0.5 + float(z0) * cell
	var h00 := _ridge_height(ax, az)
	var h10 := _ridge_height(ax + cell, az)
	var h01 := _ridge_height(ax, az + cell)
	var h11 := _ridge_height(ax + cell, az + cell)
	if tx >= tz:
		return h00 + tx * (h10 - h00) + tz * (h11 - h10)
	return h00 + tx * (h11 - h01) + tz * (h01 - h00)


func _wait_frames(p_count: int) -> void:
	for i in p_count:
		await get_tree().process_frame


func _run() -> void:
	_sun = DirectionalLight3D.new()
	_sun.name = "Sun"
	_sun.rotation_degrees = Vector3(-70.0, -30.0, 0.0)
	add_child(_sun)

	_terrain = MeshInstance3D.new()
	_terrain.name = "Terrain"
	_terrain.mesh = _build_terrain_mesh()
	_terrain.position = Vector3(2.0, 0.0, -1.0)
	add_child(_terrain)

	_mma = MultiMeshAnimator3D.new()
	_mma.name = "Population"
	add_child(_mma)
	await _wait_frames(2)

	# No-link baseline: shading disabled, no terrain valid.
	_expect(not _mma.is_shadow_light_valid(), "unlinked_light_invalid")
	_expect(not _mma.is_shadow_terrain_valid(), "unlinked_terrain_invalid")
	_expect(is_equal_approx(_mma.get_shadow_softness_texels(), 0.0), "unlinked_softness_zero")

	# Link via the serialized Inspector-style properties.
	_mma.set("shadow_light", _sun)
	_mma.set("terrain_receiver", _terrain)
	await _wait_frames(3)
	_expect(_mma.get_shadow_light() == _sun, "light_getter_matches")
	_expect(_mma.get_terrain_receiver() == _terrain, "terrain_getter_matches")
	_expect(_mma.is_shadow_light_valid(), "linked_light_valid")
	_expect(_mma.is_shadow_terrain_valid(), "linked_terrain_valid")

	var terrain_info: Dictionary = _mma.get_shadow_terrain_info()
	var resolution_x := int(terrain_info.get("resolution_x", 0))
	var resolution_z := int(terrain_info.get("resolution_z", 0))
	_expect(resolution_x >= 8 and resolution_z >= 8, "terrain_resolution_positive", "rx=%d rz=%d" % [resolution_x, resolution_z])
	_expect(resolution_x == 8 and resolution_z == 8, "terrain_matches_source_grid", "rx=%d rz=%d" % [resolution_x, resolution_z])
	_expect(_mma.get_shadow_terrain_height_texture() != null, "terrain_height_texture_exists")
	_expect(int(terrain_info.get("triangle_count", 0)) == 128, "terrain_triangle_count", "tris=%d" % int(terrain_info.get("triangle_count", 0)))

	var sample_ok := true
	var max_error := 0.0
	for sample in 9:
		var wx := -7.0 + float(sample) * 2.0
		var wz := -5.0 + float(sample) * 1.5
		# World point; terrain node is offset by (2, 0, -1), so mesh-local coordinates shift.
		var expected := _terrain_height(wx - 2.0, wz + 1.0)
		var valid := _mma.is_shadow_terrain_height_valid(wx, wz)
		var actual := _mma.sample_shadow_terrain_height(wx, wz)
		var error := absf(actual - expected)
		max_error = maxf(max_error, error)
		if not valid or error > 0.05:
			sample_ok = false
	_expect(sample_ok, "terrain_height_samples_match", "max_error=%.4f" % max_error)

	var hit = _mma.raycast_shadow_terrain(Vector3(0.0, 12.0, 0.0), Vector3(0.0, -1.0, 0.0))
	var hit_ok: bool = hit != null and absf(float(hit.y) - _terrain_height(-2.0, 1.0)) < 0.1
	_expect(hit_ok, "terrain_raycast_hits", str(hit))

	# Coarse curved grid: exact source-grid resolution and triangle sampling.
	var ridge := MeshInstance3D.new()
	ridge.name = "RidgeTerrain"
	ridge.mesh = _build_grid_mesh(4, 16.0, Callable(self, "_ridge_height"))
	ridge.position = Vector3(20.0, 0.0, 0.0)
	add_child(ridge)
	_mma.set("terrain_receiver", ridge)
	await _wait_frames(3)
	var ridge_info: Dictionary = _mma.get_shadow_terrain_info()
	var ridge_rx := int(ridge_info.get("resolution_x", 0))
	var ridge_rz := int(ridge_info.get("resolution_z", 0))
	_expect(ridge_rx == 4 and ridge_rz == 4, "terrain_detects_regular_grid", "rx=%d rz=%d" % [ridge_rx, ridge_rz])
	var ridge_max_error := 0.0
	var ridge_samples_ok := true
	for sample in 12:
		var local_x := -6.7 + float(sample) * 1.1
		var local_z := -5.9 + float(sample) * 0.9
		var expected := _ridge_triangle_height(local_x, local_z)
		var actual := _mma.sample_shadow_terrain_height(local_x + 20.0, local_z)
		var valid := _mma.is_shadow_terrain_height_valid(local_x + 20.0, local_z)
		ridge_max_error = maxf(ridge_max_error, absf(actual - expected))
		if not valid or absf(actual - expected) > 0.001:
			ridge_samples_ok = false
	_expect(ridge_samples_ok, "terrain_triangle_sampling_exact", "max_error=%.5f" % ridge_max_error)
	_mma.set("terrain_receiver", _terrain)
	ridge.queue_free()
	await _wait_frames(2)

	# Sun elevation drives direction and softness.
	var previous_softness := 100.0
	var monotonic := true
	var elevations := [10.0, 30.0, 70.0]
	for elev in elevations:
		_sun.rotation_degrees = Vector3(-float(elev), -30.0, 0.0)
		await _wait_frames(3)
		var info: Dictionary = _mma.get_shadow_light_info()
		var got_elev := float(info.get("elevation_degrees", -999.0))
		var softness := float(info.get("softness_texels", 999.0))
		var direction: Vector3 = info.get("direction", Vector3.DOWN)
		var expected_dir := -_sun.global_transform.basis.z.normalized()
		_expect(absf(got_elev - float(elev)) < 0.1, "light_elevation_%d" % int(elev), "got=%.2f" % got_elev)
		_expect(direction.distance_to(expected_dir) < 0.001, "light_direction_%d" % int(elev))
		if softness >= previous_softness:
			monotonic = false
		previous_softness = softness
	_expect(monotonic, "softness_decreases_with_higher_sun")
	_expect(is_equal_approx(_mma.get_shadow_softness_for_elevation(10.0), 4.0), "softness_low_endpoint")
	_expect(is_equal_approx(_mma.get_shadow_softness_for_elevation(70.0), 1.0), "softness_high_endpoint")
	_expect(is_equal_approx(_mma.get_shadow_softness_texels(), 1.0), "softness_follows_current_sun")

	# Configurable curve and impostor lighting settings round-trip.
	_mma.set_sat_low_sun_softness(3.5)
	_mma.set_sat_high_sun_softness(0.5)
	_expect(is_equal_approx(_mma.get_shadow_softness_for_elevation(10.0), 3.5), "softness_low_configurable")
	_expect(is_equal_approx(_mma.get_shadow_softness_for_elevation(70.0), 0.5), "softness_high_configurable")
	_mma.set_impostor_light_ambient(0.3)
	_expect(is_equal_approx(_mma.get_impostor_light_ambient(), 0.3), "ambient_roundtrip")

	# Unlinking restores invalid state.
	_mma.set("shadow_light", null)
	_mma.set("terrain_receiver", null)
	await _wait_frames(2)
	_expect(not _mma.is_shadow_light_valid(), "unlinked_light_invalid_again")
	_expect(not _mma.is_shadow_terrain_valid(), "unlinked_terrain_invalid_again")

	print("SHADOW_ENV_TEST done=1 passed=%d failed=%d" % [_passed, _failed])
	get_tree().quit(1 if _failed > 0 else 0)
