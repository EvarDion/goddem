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


func _build_terrain_mesh() -> ArrayMesh:
	var cells := 8
	var side := cells + 1
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	for iz in side:
		for ix in side:
			var x := -10.0 + 20.0 * float(ix) / float(cells)
			var z := -10.0 + 20.0 * float(iz) / float(cells)
			vertices.append(Vector3(x, _terrain_height(x, z), z))
			uvs.append(Vector2(float(ix) / float(cells), float(iz) / float(cells)))
	for iz in cells:
		for ix in cells:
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
