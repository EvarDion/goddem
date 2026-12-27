## Engine VAT runtime validation harness (Option A engine integration).
## Extends the existing benchmark scene without changing its scene tree: every
## avatar remains the stock GLB instance with AnimationPlayer/Skeleton3D/skinned
## meshes; only the engine VAT switch + Skeleton3D asset binding are added.
extends "res://main.gd"

const ENGINE_VAT_ASSET := "res://bonevat/human-priest_all.bvat.json"

var _engine_vat_enabled := false
var _engine_vat_bound := 0
var _engine_vat_failed := 0
var _engine_vat_mix := false

func _parse_options() -> void:
	super._parse_options()
	var params: Dictionary = _collect_options()
	if str(params.get("engine_vat", "0")) == "1" or str(params.get("arm", "")).begins_with("engine_vat"):
		_engine_vat_enabled = true
		_engine_vat_mix = str(params.get("arm", "")) == "engine_vat_mix"
		Engine.set_animation_backend("vat")
		print("ENGINE_VAT mode=", Engine.get_animation_backend())

func _spawn_avatars(p_scenes: Array[PackedScene], p_model_slots: int) -> void:
	super._spawn_avatars(p_scenes, p_model_slots)
	if not _engine_vat_enabled:
		return
	for avatar in _avatars:
		var skeleton := _find_skeleton(avatar)
		if skeleton == null:
			_engine_vat_failed += 1
			continue
		var mode := "legacy" if _engine_vat_mix and (_engine_vat_bound % 2) == 1 else "vat"
		skeleton.call("bonevat_set_resolver_mode", mode)
		skeleton.call("bonevat_set_asset_path", ENGINE_VAT_ASSET)
		if str(skeleton.call("bonevat_get_asset_path")) == ENGINE_VAT_ASSET:
			_engine_vat_bound += 1
		else:
			_engine_vat_failed += 1
	print("ENGINE_VAT bound=%d failed=%d backend=%s" % [_engine_vat_bound, _engine_vat_failed, Engine.get_animation_backend()])

func _find_skeleton(node: Node) -> Skeleton3D:
	if node is Skeleton3D:
		return node as Skeleton3D
	for child in node.get_children():
		var found := _find_skeleton(child)
		if found != null:
			return found
	return null

func _print_ready_summary(p_model_slots: int) -> void:
	super._print_ready_summary(p_model_slots)
	if _engine_vat_enabled and not _avatars.is_empty():
		var sk := _find_skeleton(_avatars[0])
		if sk != null:
			print("ENGINE_VAT_SAMPLE resolver=%s asset=%s" % [str(sk.call("bonevat_get_effective_resolver")), str(sk.call("bonevat_get_asset_path"))])

func _print_result_report(p_metrics: Dictionary, p_gpi: Dictionary, p_mem_deltas: Dictionary) -> void:
	super._print_result_report(p_metrics, p_gpi, p_mem_deltas)
	if _engine_vat_enabled:
		for i in range(mini(4, _avatars.size())):
			var sk := _find_skeleton(_avatars[i])
			if sk != null:
				print("ENGINE_VAT_DIAG i=%d queues=%d status=%s resolver=%s cpu_bones=%d gpu_attach=%s batched=%s batch_status=%s" % [i, int(sk.call("bonevat_get_queue_count")), str(sk.call("bonevat_get_last_status")), str(sk.call("bonevat_get_effective_resolver")), int(sk.call("bonevat_get_cpu_bone_count")), str(sk.call("bonevat_get_attachments_gpu_owned")), str(sk.call("bonevat_is_batched")), str(sk.call("bonevat_get_batch_status"))])
