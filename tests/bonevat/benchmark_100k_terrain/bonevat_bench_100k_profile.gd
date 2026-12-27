## RuntimeProfiler phase-sampling overlay for the 100K full-detail spiral benchmark.
## Extends the 100K scene unchanged; every --profile_interval_ms (default 500 ms)
## during the fly-by sample window it prints a compact SPIRAL_PROFILE JSON line
## with frame/CPU/GPU pass breakdown and subsystem timings tagged by fly-by phase.
extends "res://bonevat/bonevat_bench_100k_terrain.gd"

var _spiral_profile_interval_usec := 500000
var _spiral_profile_last_usec := 0
var _spiral_profile_count := 0


## Parses optional sampling interval then applies base 100K defaults.
func _parse_options() -> void:
	super._parse_options()
	var params: Dictionary = _collect_options()
	if params.has("profile_interval_ms"):
		_spiral_profile_interval_usec = maxi(50, int(str(params["profile_interval_ms"]))) * 1000


## Runs base frame processing and samples RuntimeProfiler during the spiral window.
func _process(p_delta: float) -> void:
	super._process(p_delta)
	if not _flyby or not _sampling or _reported:
		return
	var now_usec := Time.get_ticks_usec()
	if now_usec - _spiral_profile_last_usec < _spiral_profile_interval_usec:
		return
	_spiral_profile_last_usec = now_usec
	if not Engine.has_singleton("RuntimeProfiler"):
		return
	var profiler = Engine.get_singleton("RuntimeProfiler")
	if profiler == null:
		return
	var blob: Dictionary = profiler.get_frame_profile_blob(0.0, 64, false)
	if blob.is_empty():
		return
	_spiral_profile_count += 1
	var render_profile: Array = []
	for r_variant in blob.get("render_profile", []):
		var r: Dictionary = r_variant
		render_profile.append({"n": str(r.get("name", "")), "cpu_us": int(r.get("cpu_us", 0)), "gpu_us": int(r.get("gpu_us", 0))})
	var subsystems: Array = []
	for s_variant in blob.get("subsystems", []):
		var s: Dictionary = s_variant
		if int(s.get("inclusive_us", 0)) >= 100:
			subsystems.append({"n": str(s.get("name", "")), "us": int(s.get("inclusive_us", 0)), "excl_us": int(s.get("exclusive_us", 0))})
	var cam_pos := _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	var payload := {
		"sample": _spiral_profile_count,
		"t": float(now_usec - _sample_start_usec) / 1000000.0,
		"phase": _flyby_phase,
		"cam": [cam_pos.x, cam_pos.y, cam_pos.z],
		"frame_ms": float(blob.get("frame_time_us", 0)) / 1000.0,
		"cpu_ms": float(blob.get("engine_cpu_us", 0)) / 1000.0,
		"process_ms": float(blob.get("process_us", 0)) / 1000.0,
		"script_us": int(blob.get("script_us", 0)),
		"render_gpu_ms": float(blob.get("render_gpu_us", 0)) / 1000.0,
		"render_submit_us": int(blob.get("render_cpu_submit_us", 0)),
		"render_counts": blob.get("render_counts", {}),
		"render_profile": render_profile,
		"subsystems": subsystems,
	}
	print("SPIRAL_PROFILE %s" % JSON.stringify(payload))
