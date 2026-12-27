## Engine VAT runtime validation harness (Option A engine integration).
## Extends the existing benchmark scene without changing its scene tree: every
## avatar remains the stock GLB instance with AnimationPlayer/Skeleton3D/skinned
## meshes; only the engine VAT switch + Skeleton3D asset binding are added.
## M10 mode also validates engine SAT/temporal assets + shared timeline queries.
extends "res://main.gd"

const ENGINE_VAT_ASSET := "res://bonevat/human-priest_all.bvat.json"
const ENGINE_SAT_ASSET := "res://sat/single96/human-priest_Walk_sdf.json"
const ENGINE_TEMPORAL_SAT_ASSET := "res://bonevat/sat_m6/human-priest_Walk_temporal16.json"
const M10_SAMPLE_COUNT := 16

var _engine_vat_enabled := false
var _engine_vat_bound := 0
var _engine_vat_failed := 0
var _engine_vat_mix := false
var _m10_enabled := false
var _m10_sat_bound := 0
var _m10_temporal_bound := 0
var _m10_validation_ok := false
var _m10_negative := false
var _m10_negative_ok := true
var _m10_checks := 0
var _m10_failures := 0
var _m10_check_pending := false
var _m10_start_usec := 0
var _m10_step := 0
var _m10_step_label := "walk"
var _m10_skip_checks := 0
var _m10_max_phase_error := 0.0
var _m10_step_checks: Dictionary = {}
var _m10_step_failures: Dictionary = {}
var _m10_step_max_error: Dictionary = {}
var _m10_failure_logged := 0
var _prop_check_enabled := false
var _prop_node: Node3D = null
var _prop_initial_transform := Transform3D.IDENTITY
var _prop_initial_valid := false
var _prop_name := ""

func _parse_options() -> void:
	super._parse_options()
	var params: Dictionary = _collect_options()
	if str(params.get("engine_vat", "0")) == "1" or str(params.get("arm", "")).begins_with("engine_vat"):
		_engine_vat_enabled = true
		_engine_vat_mix = str(params.get("arm", "")) == "engine_vat_mix"
		Engine.set_animation_backend("vat")
		print("ENGINE_VAT mode=", Engine.get_animation_backend())
	if str(params.get("m10", "0")) == "1":
		_m10_enabled = true
	if str(params.get("m10_negative", "0")) == "1":
		_m10_negative = true
	if str(params.get("prop_check", "0")) == "1":
		_prop_check_enabled = true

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
	if _prop_check_enabled and not _avatars.is_empty():
		var attachment := _find_first_bone_attachment(_avatars[0])
		if attachment != null:
			_prop_name = str(attachment.name)
			for child in attachment.get_children():
				if child is Node3D:
					_prop_node = child as Node3D
					break
			if _prop_node != null:
				_prop_initial_transform = _prop_node.global_transform
				_prop_initial_valid = true
				print("ENGINE_PROP_CHECK_START avatar=0 attachment=%s prop=%s gpu_attach=%s" % [_prop_name, str(_prop_node.name), str(_find_skeleton(_avatars[0]).call("bonevat_get_attachments_gpu_owned"))])
	if _m10_enabled:
		_m10_bind_assets()

func _m10_bind_assets() -> void:
	var sat_good: Dictionary = Engine.call("bonevat_validate_sat_asset", ENGINE_SAT_ASSET)
	var temporal_good: Dictionary = Engine.call("bonevat_validate_temporal_sat_asset", ENGINE_TEMPORAL_SAT_ASSET)
	var sat_bad: Dictionary = Engine.call("bonevat_validate_sat_asset", ENGINE_TEMPORAL_SAT_ASSET)
	var temporal_bad: Dictionary = Engine.call("bonevat_validate_temporal_sat_asset", ENGINE_SAT_ASSET)
	var phase_value := float(Engine.call("bonevat_timeline_phase", 0.5, 2.0, true))
	var sample_mid: Dictionary = Engine.call("bonevat_compute_timeline_sample", 0.03125, 1.0, true, M10_SAMPLE_COUNT)
	var sample_nonloop: Dictionary = Engine.call("bonevat_compute_timeline_sample", 0.5, 1.0, false, 5)
	var math_ok := absf(phase_value - 0.25) < 0.000001 \
		and bool(sample_mid.get("valid", false)) \
		and int(sample_mid.get("index0", -1)) == 0 \
		and int(sample_mid.get("index1", -1)) == 1 \
		and absf(float(sample_mid.get("alpha", -1.0)) - 0.5) < 0.000001 \
		and bool(sample_nonloop.get("valid", false)) \
		and int(sample_nonloop.get("index0", -1)) == 2 \
		and int(sample_nonloop.get("index1", -1)) == 3 \
		and absf(float(sample_nonloop.get("alpha", -1.0)) - 0.0) < 0.000001
	_m10_validation_ok = bool(sat_good.get("ok", false)) \
		and bool(temporal_good.get("ok", false)) \
		and not bool(sat_bad.get("ok", true)) \
		and not bool(temporal_bad.get("ok", true)) \
		and str(sat_good.get("clip", "")) == "Walk" \
		and int(sat_good.get("frames", 0)) == 16 \
		and int(sat_good.get("rows", 0)) == 144 \
		and str(temporal_good.get("format", "")) == "bvat_temporal_sdf_v1" \
		and int(temporal_good.get("frames", 0)) == 16 \
		and math_ok
	print("ENGINE_M10_VALIDATE ok=%d math_ok=%d sat_good=%s temporal_good=%s sat_bad=%s temporal_bad=%s" % [
		1 if _m10_validation_ok else 0, 1 if math_ok else 0,
		1 if bool(sat_good.get("ok", false)) else 0,
		1 if bool(temporal_good.get("ok", false)) else 0,
		1 if bool(sat_bad.get("ok", false)) else 0,
		1 if bool(temporal_bad.get("ok", false)) else 0,
	])
	if _m10_negative and not _avatars.is_empty():
		var neg_skeleton := _find_skeleton(_avatars[_avatars.size() - 1])
		if neg_skeleton != null:
			neg_skeleton.call("bonevat_set_sat_asset_path", ENGINE_TEMPORAL_SAT_ASSET)
			var sat_failed := str(neg_skeleton.call("bonevat_get_sat_status")).begins_with("failed:") \
				and neg_skeleton.call("bonevat_get_sat_texture") == null
			var sat_status := str(neg_skeleton.call("bonevat_get_sat_status"))
			neg_skeleton.call("bonevat_set_temporal_sat_asset_path", ENGINE_SAT_ASSET)
			var temporal_failed := str(neg_skeleton.call("bonevat_get_temporal_sat_status")).begins_with("failed:") \
				and neg_skeleton.call("bonevat_get_temporal_sat_texture") == null
			var temporal_status := str(neg_skeleton.call("bonevat_get_temporal_sat_status"))
			_m10_negative_ok = sat_failed and temporal_failed
			_m10_validation_ok = _m10_validation_ok and _m10_negative_ok
			print("ENGINE_M10_BIND_FALLBACK ok=%d sat_failed=%d temporal_failed=%d sat_status=%s temporal_status=%s" % [
				1 if _m10_negative_ok else 0, 1 if sat_failed else 0, 1 if temporal_failed else 0, sat_status, temporal_status,
			])
	for avatar in _avatars:
		var skeleton := _find_skeleton(avatar)
		if skeleton == null:
			continue
		skeleton.call("bonevat_set_sat_asset_path", ENGINE_SAT_ASSET)
		var sat_info: Dictionary = skeleton.call("bonevat_get_sat_asset_info")
		if str(skeleton.call("bonevat_get_sat_status")) == "bound" \
				and skeleton.call("bonevat_get_sat_texture") != null \
				and int(sat_info.get("frames", 0)) == 16 \
				and int(sat_info.get("rows", 0)) == 144:
			_m10_sat_bound += 1
		skeleton.call("bonevat_set_temporal_sat_asset_path", ENGINE_TEMPORAL_SAT_ASSET)
		var temporal_info: Dictionary = skeleton.call("bonevat_get_temporal_sat_asset_info")
		if str(skeleton.call("bonevat_get_temporal_sat_status")) == "bound" \
				and skeleton.call("bonevat_get_temporal_sat_texture") != null \
				and str(temporal_info.get("format", "")) == "bvat_temporal_sdf_v1" \
				and int(temporal_info.get("frames", 0)) == 16:
			_m10_temporal_bound += 1
	print("ENGINE_M10_BIND avatars=%d sat_bound=%d temporal_bound=%d" % [_avatars.size(), _m10_sat_bound, _m10_temporal_bound])

func _find_first_bone_attachment(node: Node) -> BoneAttachment3D:
	if node is BoneAttachment3D:
		return node as BoneAttachment3D
	for child in node.get_children():
		var found := _find_first_bone_attachment(child)
		if found != null:
			return found
	return null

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

func _process(p_delta: float) -> void:
	super._process(p_delta)
	if not _m10_enabled:
		return
	if not _sampling or _reported or _avatars.is_empty():
		return
	if _m10_start_usec == 0:
		_m10_start_usec = _sample_start_usec
	_m10_run_schedule()
	if _m10_check_pending:
		return
	_m10_check_pending = true
	call_deferred("_m10_deferred_check")

func _m10_run_schedule() -> void:
	var elapsed := float(Time.get_ticks_usec() - _m10_start_usec) / 1000000.0
	var schedule := [
		[0.40, "pause", "pause"],
		[0.95, "resume_speed2", "resume_speed2"],
		[1.45, "seek_plus025", "seek"],
		[1.95, "speed1", "speed1"],
		[2.45, "clip_idle", "clip_idle"],
		[2.95, "clip_walk", "clip_walk"],
		[3.45, "resolve_legacy", "resolve_legacy"],
		[3.75, "resolve_vat", "resolve_vat"],
	]
	while _m10_step < schedule.size() and elapsed >= float(schedule[_m10_step][0]):
		var step_name := str(schedule[_m10_step][1])
		var action := str(schedule[_m10_step][2])
		_m10_step += 1
		_m10_apply_action(action)
		_m10_step_label = step_name
		_m10_skip_checks = 1

func _m10_apply_action(p_action: String) -> void:
	match p_action:
		"pause":
			for i in _avatar_players.size():
				var players: Array = _avatar_players[i]
				for player_variant in players:
					var player := player_variant as AnimationPlayer
					if player != null:
						player.pause()
		"resume_speed2":
			for i in _avatar_players.size():
				var players: Array = _avatar_players[i]
				for player_variant in players:
					var player := player_variant as AnimationPlayer
					if player != null:
						player.play(_clip)
						player.speed_scale = 2.0
		"seek":
			_seek_all_players_normalized_offset(0.25)
		"speed1":
			_set_all_players_speed_scale(1.0)
		"clip_idle":
			_clip = "Idle"
			_reconfigure_all_avatar_animations()
		"clip_walk":
			_clip = "Walk"
			_reconfigure_all_avatar_animations()
		"resolve_legacy":
			var sk := _find_skeleton(_avatars[0])
			if sk != null:
				sk.call("bonevat_set_resolver_mode", "legacy")
		"resolve_vat":
			var sk := _find_skeleton(_avatars[0])
			if sk != null:
				sk.call("bonevat_set_resolver_mode", "vat")

func _m10_deferred_check() -> void:
	_m10_check_pending = false
	if _avatars.is_empty() or not _m10_enabled:
		return
	if _m10_skip_checks > 0:
		_m10_skip_checks -= 1
		return
	var skeleton := _find_skeleton(_avatars[0])
	var player := _first_player_for_avatar(0)
	if skeleton == null or player == null:
		_m10_record_check(false, 1.0, "missing skeleton/player")
		return
	if player.get_current_animation_length() <= 0.0:
		return
	var state: Dictionary = skeleton.call("bonevat_get_timeline_state")
	var expected_clip := str(player.get_assigned_animation())
	var expected_pos := float(player.get_current_animation_position())
	var expected_len := float(player.get_current_animation_length())
	var expected_phase := fposmod(expected_pos / expected_len, 1.0)
	var state_phase := float(state.get("phase", -1.0))
	var phase_error := absf(fposmod(state_phase - expected_phase + 0.5, 1.0) - 0.5)
	var ok := true
	var detail := ""
	if str(state.get("clip", "")) != expected_clip:
		ok = false
		detail += "clip(state=%s player=%s) " % [str(state.get("clip", "")), expected_clip]
	if absf(float(state.get("duration", 0.0)) - expected_len) > 0.03:
		ok = false
		detail += "duration(state=%.4f player=%.4f) " % [float(state.get("duration", 0.0)), expected_len]
	if phase_error > 0.003:
		ok = false
		detail += "phase(state=%.5f player=%.5f err=%.5f) " % [state_phase, expected_phase, phase_error]
	if bool(state.get("playing", false)) != player.is_playing():
		ok = false
		detail += "playing(state=%s player=%s) " % [str(state.get("playing", "")), str(player.is_playing())]
	if absf(float(state.get("playback_speed", 0.0)) - float(player.get_playing_speed())) > 0.05:
		ok = false
		detail += "speed(state=%.3f player=%.3f) " % [float(state.get("playback_speed", 0.0)), float(player.get_playing_speed())]
	if bool(state.get("looping", false)) != true:
		ok = false
		detail += "looping=false "
	var expected_resolver := str(skeleton.call("bonevat_get_effective_resolver"))
	var source := str(state.get("source", ""))
	if expected_resolver == "legacy":
		if source != "legacy":
			ok = false
			detail += "source=%s expected=legacy " % source
	else:
		if source != "vat" and source != "legacy_fallback":
			ok = false
			detail += "source=%s expected=vat/legacy_fallback " % source
	var sample: Dictionary = skeleton.call("bonevat_sample_timeline", M10_SAMPLE_COUNT)
	var expected_sample: Dictionary = Engine.call("bonevat_compute_timeline_sample", float(state.get("time", 0.0)), float(state.get("duration", 0.0)), bool(state.get("looping", true)), M10_SAMPLE_COUNT)
	if not bool(sample.get("valid", false)) \
			or int(sample.get("index0", -1)) != int(expected_sample.get("index0", -2)) \
			or int(sample.get("index1", -1)) != int(expected_sample.get("index1", -2)) \
			or absf(float(sample.get("alpha", -1.0)) - float(expected_sample.get("alpha", -2.0))) > 0.000001:
		ok = false
		detail += "sample_mismatch "
	var query: Dictionary = skeleton.call("bonevat_query_shadow_timeline")
	var clip_matches_walk := expected_clip == "Walk"
	if bool(query.get("sat_bound", false)) != true or bool(query.get("temporal_bound", false)) != true:
		ok = false
		detail += "sat_bindings_missing "
	if bool(query.get("sat_clip_match", false)) != clip_matches_walk:
		ok = false
		detail += "sat_clip_match=%s expected=%s " % [str(query.get("sat_clip_match", "")), str(clip_matches_walk)]
	if bool(query.get("temporal_clip_match", false)) != clip_matches_walk:
		ok = false
		detail += "temporal_clip_match=%s expected=%s " % [str(query.get("temporal_clip_match", "")), str(clip_matches_walk)]
	var expected_sample_status := "ok" if clip_matches_walk else "clip_mismatch"
	if str(query.get("sample_status", "")) != expected_sample_status:
		ok = false
		detail += "sample_status=%s expected=%s " % [str(query.get("sample_status", "")), expected_sample_status]
	if clip_matches_walk:
		var temporal_expected: Dictionary = Engine.call("bonevat_compute_timeline_sample", float(state.get("time", 0.0)), float(state.get("duration", 0.0)), bool(state.get("looping", true)), M10_SAMPLE_COUNT)
		if int(query.get("sample_index0", -1)) != int(temporal_expected.get("index0", -2)) \
				or int(query.get("sample_index1", -1)) != int(temporal_expected.get("index1", -2)) \
				or absf(float(query.get("sample_alpha", -1.0)) - float(temporal_expected.get("alpha", -2.0))) > 0.000001:
			ok = false
			detail += "temporal_sample_mismatch "
	if _sat and _sat_ref_player != null:
		var sat_offset_error := absf(fposmod(float(query.get("phase", 0.0)) - _sat_ref_phase0 - _sat_current_phase_offset + 0.5, 1.0) - 0.5)
		if sat_offset_error > 0.02:
			ok = false
			detail += "sat_phase_offset_err=%.4f " % sat_offset_error
	_m10_record_check(ok, phase_error, detail)

func _first_player_for_avatar(p_index: int) -> AnimationPlayer:
	if p_index < 0 or p_index >= _avatar_players.size():
		return null
	var players: Array = _avatar_players[p_index]
	if players.is_empty():
		return null
	return players[0] as AnimationPlayer

func _m10_record_check(p_ok: bool, p_phase_error: float, p_detail: String) -> void:
	_m10_checks += 1
	var label := _m10_step_label
	if not _m10_step_checks.has(label):
		_m10_step_checks[label] = 0
		_m10_step_failures[label] = 0
		_m10_step_max_error[label] = 0.0
	_m10_step_checks[label] = int(_m10_step_checks[label]) + 1
	_m10_step_max_error[label] = maxf(float(_m10_step_max_error[label]), p_phase_error)
	_m10_max_phase_error = maxf(_m10_max_phase_error, p_phase_error)
	if not p_ok:
		_m10_failures += 1
		_m10_step_failures[label] = int(_m10_step_failures[label]) + 1
		if _m10_failure_logged < 8:
			_m10_failure_logged += 1
			print("ENGINE_M10_FAIL step=%s detail=%s" % [label, p_detail])

func _print_result_report(p_metrics: Dictionary, p_gpi: Dictionary, p_mem_deltas: Dictionary) -> void:
	super._print_result_report(p_metrics, p_gpi, p_mem_deltas)
	if _engine_vat_enabled:
		for i in range(mini(4, _avatars.size())):
			var sk := _find_skeleton(_avatars[i])
			if sk != null:
				print("ENGINE_VAT_DIAG i=%d queues=%d status=%s resolver=%s cpu_bones=%d gpu_attach=%s batched=%s batch_status=%s" % [i, int(sk.call("bonevat_get_queue_count")), str(sk.call("bonevat_get_last_status")), str(sk.call("bonevat_get_effective_resolver")), int(sk.call("bonevat_get_cpu_bone_count")), str(sk.call("bonevat_get_attachments_gpu_owned")), str(sk.call("bonevat_is_batched")), str(sk.call("bonevat_get_batch_status"))])
	if _prop_check_enabled and _prop_initial_valid and _prop_node != null:
		var moved := _prop_node.global_transform.origin.distance_to(_prop_initial_transform.origin)
		var moved_basis := 0.0
		var b0 := _prop_initial_transform.basis
		var b1 := _prop_node.global_transform.basis
		for row in 3:
			for col in 3:
				moved_basis = maxf(moved_basis, absf(b0[row][col] - b1[row][col]))
		var sk := _find_skeleton(_avatars[0])
		var gpu_owned := bool(sk.call("bonevat_get_attachments_gpu_owned"))
		var gdr_anim := bool(Engine.call("is_gdr_stage_enabled", "gpu_animation"))
		var gdr_spatial := bool(Engine.call("is_gdr_stage_enabled", "gpu_spatial_processing"))
		var gpu_path_available := gdr_anim and gdr_spatial
		var prop_ok := true
		if gpu_owned:
			prop_ok = gpu_path_available
		else:
			prop_ok = moved > 0.001 or moved_basis > 0.001
		print("ENGINE_PROP_CHECK ok=%d attachment=%s prop=%s moved_origin=%.5f moved_basis=%.5f gpu_owned=%s cpu_bones=%d gdr_anim=%s gdr_spatial=%s" % [
			1 if prop_ok else 0, _prop_name, str(_prop_node.name), moved, moved_basis, str(gpu_owned),
			int(sk.call("bonevat_get_cpu_bone_count")), str(gdr_anim), str(gdr_spatial)])
	if _m10_enabled:
		var ok := _m10_validation_ok and _m10_failures == 0 and _m10_checks > 30 \
			and _m10_sat_bound == _avatars.size() and _m10_temporal_bound == _avatars.size()
		print("ENGINE_M10_SUMMARY ok=%d validation_ok=%d sat_bound=%d temporal_bound=%d avatars=%d checks=%d failures=%d max_phase_error=%.6f" % [
			1 if ok else 0, 1 if _m10_validation_ok else 0, _m10_sat_bound, _m10_temporal_bound,
			_avatars.size(), _m10_checks, _m10_failures, _m10_max_phase_error,
		])
		for label in _m10_step_checks.keys():
			print("ENGINE_M10_STEP name=%s checks=%d failures=%d max_phase_error=%.6f" % [
				str(label), int(_m10_step_checks[label]), int(_m10_step_failures[label]), float(_m10_step_max_error[label]),
			])
