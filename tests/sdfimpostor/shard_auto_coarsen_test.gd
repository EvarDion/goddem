extends Node3D

## Automatic spatial shard cell-size coarsening when 512-cell cap is exceeded.

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const MANIFEST_PATH := "res://sdfimpostor/human_priest_anim/manifest.json"
const GRID := 23
const SPACING := 16.0

var _failed := 0
var _passed := 0


func _ready() -> void:
	_run.call_deferred()


func _expect(p_condition: bool, p_label: String, p_detail: String = "") -> void:
	if p_condition:
		_passed += 1
		print("AUTO_COARSEN_PASS %s %s" % [p_label, p_detail])
	else:
		_failed += 1
		push_error("AUTO_COARSEN_FAIL %s %s" % [p_label, p_detail])


func _find_first(p_node: Node, p_type: String) -> Node:
	if p_node.is_class(p_type):
		return p_node
	for child in p_node.get_children():
		var found := _find_first(child, p_type)
		if found != null:
			return found
	return null


func _find_skinned_mesh(p_node: Node) -> MeshInstance3D:
	if p_node is MeshInstance3D and (p_node as MeshInstance3D).get_skin() != null:
		return p_node as MeshInstance3D
	for child in p_node.get_children():
		var found := _find_skinned_mesh(child)
		if found != null:
			return found
	return null


func _wait_frames(p_count: int) -> void:
	for i in p_count:
		await get_tree().process_frame


func _grid_transform(p_index: int) -> Transform3D:
	const HALF_COLS := 11.0
	var x := (float(p_index % GRID) - HALF_COLS) * SPACING
	var z := (float(p_index / GRID) - HALF_COLS) * SPACING
	return Transform3D(Basis.IDENTITY, Vector3(x, 0.0, z))


func _run() -> void:
	# SDF impostor renderer auto coarsening.
	var impostor_animator := MultiMeshAnimator3D.new()
	impostor_animator.name = "AutoCoarsenImpostors"
	add_child(impostor_animator)
	impostor_animator.set_spatial_shard_cell_size(16.0)
	await _wait_frames(2)
	var impostor_ids: Array[int] = []
	for i in range(GRID * GRID):
		var eid: int = impostor_animator.add_impostor_entity(_grid_transform(i), MANIFEST_PATH, 0)
		if eid <= 0:
			_expect(false, "impostor_add", "idx=%d" % i)
			get_tree().quit(1)
			return
		impostor_animator.stop(eid)
		impostor_ids.append(eid)
	await _wait_frames(4)
	var impostor_stats: Dictionary = impostor_animator.get_population_statistics()
	var imp_render: Dictionary = impostor_stats.get("impostor", {})
	var imp_cell := float(imp_render.get("spatial_shard_cell_size", 0.0))
	var imp_shards := int(imp_render.get("shard_count", 0))
	var imp_auto := int(imp_render.get("spatial_shard_auto_coarsen_count", 0))
	_expect(int(impostor_stats.get("entity_count", 0)) == GRID * GRID, "impostor_entity_count_preserved", str(impostor_stats))
	_expect(imp_auto >= 1, "impostor_auto_coarsen_triggered", str(imp_render))
	_expect(absf(imp_cell - 28.0) < 0.5, "impostor_cell_size_28", "cell=%.2f" % imp_cell)
	_expect(imp_shards > 1 and imp_shards <= 196, "impostor_shards_under_budget", "shards=%d" % imp_shards)
	_expect(int(imp_render.get("active_entity_count", 0)) == GRID * GRID, "impostor_all_visible", str(imp_render))
	# Move one entity within the coarsened grid and confirm normal move works.
	impostor_animator.set_entity_transform(impostor_ids[0], Transform3D(Basis.IDENTITY, Vector3(28.0, 0.0, 0.0)))
	await _wait_frames(3)
	var moved_stats: Dictionary = impostor_animator.get_population_statistics()
	_expect(int(moved_stats.get("entity_count", 0)) == GRID * GRID, "impostor_move_keeps_count", str(moved_stats.get("impostor", {})))
	_expect(int(moved_stats.get("impostor", {}).get("spatial_shard_auto_coarsen_count", 0)) == imp_auto, "impostor_move_no_recoarsen")
	impostor_animator.queue_free()
	await _wait_frames(2)

	# VAT renderer auto coarsening via a real rig.
	var template := (load(MODEL_PATH) as PackedScene).instantiate()
	var skeleton := _find_first(template, "Skeleton3D") as Skeleton3D
	var mesh := _find_skinned_mesh(template)
	var rig := MultiMeshAnimatorRig.new()
	rig.set_profile_id("auto-coarsen-probe")
	var captured := rig.capture_from_skeleton(skeleton, mesh.get_skin(), "res://bonevat/human-priest_all.bonevat.json")
	if not captured:
		captured = rig.capture_from_skeleton(skeleton, mesh.get_skin(), "res://bonevat/human-priest_all.bvat.json")
	_expect(captured, "vat_rig_captured")
	if not captured:
		template.free()
		get_tree().quit(1)
		return
	var vat_animator := MultiMeshAnimator3D.new()
	vat_animator.name = "AutoCoarsenVat"
	add_child(vat_animator)
	vat_animator.set_spatial_shard_cell_size(16.0)
	await _wait_frames(2)
	var walk_id := rig.find_animation(StringName("Walk"))
	var vat_ids: Array[int] = []
	for i in range(GRID * GRID):
		var eid: int = vat_animator.add_entity(Transform3D(Basis.IDENTITY, _grid_transform(i).origin), rig, walk_id)
		if eid <= 0:
			_expect(false, "vat_add", "idx=%d" % i)
			template.free()
			get_tree().quit(1)
			return
		vat_ids.append(eid)
	await _wait_frames(4)
	var vat_stats: Dictionary = vat_animator.get_population_statistics()
	var vat_render: Dictionary = vat_stats.get("render", {})
	var vat_cell := float(vat_render.get("spatial_shard_cell_size", 0.0))
	var vat_auto := int(vat_render.get("spatial_shard_auto_coarsen_count", 0))
	var vat_shards := int(vat_render.get("spatial_shards", 0))
	var vat_batches := int(vat_render.get("batches", 0))
	_expect(int(vat_stats.get("entity_count", 0)) == GRID * GRID, "vat_entity_count_preserved", str(vat_stats))
	_expect(vat_auto >= 1, "vat_auto_coarsen_triggered", str(vat_render))
	_expect(absf(vat_cell - 28.0) < 0.5, "vat_cell_size_28", "cell=%.2f" % vat_cell)
	_expect(vat_batches > 0 and vat_shards <= vat_batches * 196, "vat_shards_under_budget", "shards=%d batches=%d" % [vat_shards, vat_batches])
	_expect(vat_shards < vat_batches * (GRID * GRID), "vat_shards_below_uncapped_count", "shards=%d batches=%d" % [vat_shards, vat_batches])
	_expect(int(vat_render.get("active_batch_entries", 0)) == GRID * GRID * vat_batches, "vat_all_entries_active", str(vat_render))
	# Live explicit cell-size set after auto coarsen re-bins and resets auto count.
	vat_animator.set_spatial_shard_cell_size(64.0)
	await _wait_frames(3)
	var rebin_stats: Dictionary = vat_animator.get_population_statistics()
	var rebin_render: Dictionary = rebin_stats.get("render", {})
	_expect(absf(float(rebin_render.get("spatial_shard_cell_size", 0.0)) - 64.0) < 0.01, "explicit_cell_size_rebin", str(rebin_render))
	_expect(int(rebin_render.get("spatial_shard_auto_coarsen_count", -1)) == 0, "explicit_cell_size_resets_auto_count", str(rebin_render))
	_expect(int(rebin_stats.get("entity_count", 0)) == GRID * GRID, "explicit_rebin_keeps_entities", str(rebin_stats))
	vat_animator.queue_free()
	await _wait_frames(2)
	template.free()
	print("AUTO_COARSEN_TEST done=1 passed=%d failed=%d" % [_passed, _failed])
	get_tree().quit(1 if _failed > 0 else 0)
