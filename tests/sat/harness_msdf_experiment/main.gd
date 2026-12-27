## Avatar animation benchmark: stock Godot scene tree + AnimationPlayer only.
## No C#/.NET runtime, no custom multithreaded animator.
##
## Query switches (web location.search / native `--key=value` user args):
##   clip=Walk|Idle|Run   (default Walk)
##   anim=1|0             (default 1; 0 pauses at first pose)
##   shadows=0|1          (default 0)
##   sun-elevation=<deg>  (default -50; directional sun pitch. Small negative
##                         values (e.g. -5..-12) give long sunrise/sunset shadows
##                         for RTS/city-builder style coverage)
##   sun-azimuth=<deg>    (default -30; directional sun yaw)
##   sun_orbit_deg_s=<deg/s> (default 0 = off; rotates sun azimuth steadily during the
##                         run so moving-light shadow following can be verified)
##   sun_tilt_deg_s=<deg/s>  (default 0 = off; sweeps sun pitch between -88 and -5
##                         and bounces at the limits)
##   cam_orbit_deg_s=<deg/s> (default 0 = off; orbits the demo camera around its
##                         focus during the run; also exercises camera-driven SAT
##                         LOD switches)
##   input_selftest=1     (default 0; injects a scripted key/mouse sequence
##                         through Input.parse_input_event to verify the
##                         interactive camera/sun handlers)
##   anim_phase=<0..1>    (optional normalized clip phase offset; with anim=0 pauses
##                         at that phase instead of the first frame)
##   anim_speed=<scale>   (default 1; AnimationPlayer speed_scale for all avatars)
##   anim_change_test=1   (scripted runtime animation test: pause/hold, 2x speed,
##                         normalized seek, 1x, then clip switches Idle -> Run ->
##                         Walk with SAT phase-sync checks; sample >= 4 s, needs
##                         baked Walk/Idle/Run atlases; prefers DDS)
##   clip_change_test=<clip> (switch all avatars to <clip> once during sample)
##   clip_change_time=<s> (default 0.5; sample-relative clip_change_test time)
##   Interactive controls (window focus only; automated runs send no input so the
##   default camera, sun and workload are byte-for-byte unchanged):
##     Camera: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom,
##             W/A/S/D move horizontally, Q/E rotate around focus,
##             R/F raise/lower elevation, Shift fast, Home reset.
##     Sun:    Left/Right rotate azimuth, Up/Down raise/lower sun,
##             L toggle auto-orbit, G reset sun.
##   lights=N             (default 0; N shadow-casting OmniLight3D ring lights,
##                         casting only when shadows=1)
##   move=0|1             (default 0; advance/rotate every avatar root each
##                         frame, reproducing moving-root render-list/AABB churn)
##   terrain=1|0          (default 0; replace the flat ground plane with a
##                         procedural heightfield terrain mesh, place every
##                         avatar on the surface and project SAT shadows onto
##                         the terrain contours; output is clipped at the mesh
##                         bounds and the shadow slots are GPU-driven)
##   terrain_height=<m>   (optional terrain height amplitude override in metres)
##   terrain_resolution=N (optional heightfield cell count per side; default auto)
##   avatar_yaw=<deg>     (default 0; initial yaw applied to every avatar root
##                         before SAT setup, for shadow-orientation checks)
##   avatar_yaw_step=<deg> (default 0; additional yaw per avatar index so a
##                         crowd can show many baked shadow orientations at once)
##   avatar_spin_deg_s=<deg/s> (default 0; continuously rotate every avatar root
##                         in place; SAT refreshes its cached transforms and
##                         rebuilds rotated shadow quads at scan cadence)
##   count=100            (default 100)
##   models=1|4           (default 4; 1 = elf-hunter only, 4 = round-robin)
##   profile=1|0          (default 0; emit RuntimeProfiler frame blob)
##   profile_nodes=250     (node rows kept in the profiler blob)
##   profile_min_us=0      (omit node rows below this total time)
##   gpu_txn=1|0           (default 0; emit GpuTransactionProfiler frame summary)
##   gpu_txn_detail=1|0    (default 1; detail ring recording; 0 = aggregates only)
##   gpu_txn_events=N      (default 0; include up to N sampled detail events)
##   gpu_txn_resources=1|0 (default 0; resolve top buffer uploads via registry)
##   quit=1               (quit after printing result)
##   fpscap=N             (default 0 = uncapped; N > 0 caps Engine.max_fps at N fps at runtime)
##   shot=<path>          (save the last rendered frame as PNG)
##   hud=0|1              (default 1; 0 hides the HUD for pixel comparisons)
##   trace_wait=<seconds> (default 0; pause after warmup before sample so an
##                         external profiler can attach to the sample window)
##   flyby=1|0             (default 0; deterministic cinematic fly-by during the
##                         sample window: hold at top facing the crowd center,
##                         slowly descend, hold close-up for detail, then zoom
##                         back out with accelerating speed; default camera and
##                         workload unchanged when off)
##   flyby_record=<dir>    (optional visual-only PNG sequence recorder during flyby;
##                         not for timing measurements because readback slows frames)
##   sample_seconds=N      (default 5.0, or 50.0 when flyby=1; flyby total window =
##                         settle + descent + close-up hold + ascent)
##   flyby_timeline=1|0    (default 1; 0 suppresses the per-0.25s JSON timeline
##                         during timing runs and samples compact stats ~1/s and
##                         at phase changes instead)
##   flyby_frame_trace=<path> (optional per-frame JSONL trace written at the end;
##                         off by default, adds a stats query per frame)
##   gdr_anim_lod_profile=balanced|aggressive (optional runtime profile override)
##   gdr_anim_scheduler=phase_buckets|disabled
##   gdr_anim_lod_buckets=auto|1|2|4|8|16
##   gdr_anim_lod_lod0=bucket|preserve
##   gdr_anim_lod_budget_ms=<positive ms> (adaptive controller budget)
##   gdr_anim_lod_min_pose_hz=<non-negative Hz> (Auto minimum pose refresh guard)
##   gdr_anim_lod_diagnostics=1|0 (enable diagnostic counters)
## Avatars are laid out in a square-ish grid. The camera and ground scale with
## the grid so every avatar stays in view at larger counts.
extends Node3D

const MODEL_PATHS := [
	"res://assets/avatars/elf-hunter.glb",
	"res://assets/avatars/dwarf-knight.glb",
	"res://assets/avatars/dwarf-berserker.glb",
	"res://assets/avatars/human-priest.glb",
]

const WARMUP_SECONDS := 2.0
const SAMPLE_SECONDS := 5.0
const SAT_FULL_UPLOAD_RUN_THRESHOLD := 16
const MIN_WARMUP_FRAMES := 20
const WARMUP_HISTORY_SIZE := 8
const WARMUP_STABLE_FRAMES := 5
const WARMUP_STABLE_TOLERANCE := 0.35
const MIN_SAMPLE_FRAMES := 5
const LIVE_HUD_WINDOW_SECONDS := 0.5
const GRID_SPACING := 1.8
const TERRAIN_EXTENT_FACTOR := 1.45
const TERRAIN_TARGET_CELL_METERS := 1.5
const TERRAIN_MIN_RESOLUTION := 20
const TERRAIN_MAX_RESOLUTION := 160
const TERRAIN_HEIGHT_FRACTION := 0.035
const TERRAIN_MIN_HEIGHT_METERS := 0.9
const TERRAIN_MAX_HEIGHT_METERS := 5.0
const TERRAIN_SAT_GRID_RESOLUTION := 8
const FLYBY_TIMELINE_INTERVAL := 0.25
const FLYBY_QUIET_SAMPLE_INTERVAL := 1.0
# Spiral fly-by: 8 s stationary settle at the top facing the crowd center, then
# a slow eased descent (14 s), a close-up detail hold (8 s) and an accelerating
# zoom-out ascent (20 s) at the 50 s default. The timeline scales to the
# requested sample duration.
const FLYBY_SETTLE_SECONDS := 8.0
const FLYBY_DEFAULT_SAMPLE_SECONDS := 50.0
const FLYBY_DESCENT_SECONDS := 14.0
const FLYBY_CLOSEUP_SECONDS := 8.0
const FLYBY_ASCENT_SECONDS := 20.0
const FLYBY_DESCENT_TURNS := 0.25
const FLYBY_CLOSEUP_TURNS := 0.10
const FLYBY_ASCENT_TURNS := 0.50
const FLYBY_TOP_HEIGHT_FACTOR := 1.6
const FLYBY_TOP_HEIGHT_MARGIN := 4.0
const FLYBY_TOP_RADIUS_FACTOR := 0.32
const FLYBY_BOTTOM_HEIGHT_MIN := 2.2
const FLYBY_BOTTOM_HEIGHT_MAX := 5.0
const FLYBY_BOTTOM_RADIUS_MIN := 3.0
const FLYBY_BOTTOM_RADIUS_MAX := 10.0

var _clip := "Walk"
var _animate := true
var _anim_phase := 0.0
var _anim_speed := 1.0
var _anim_change_test := false
var _shadows := false
var _lights := 0
var _move := false
var _terrain_enabled := false
var _terrain_height_override := -1.0
var _terrain_resolution_override := 0
var _terrain_size := 40.0
var _terrain_resolution := 20
var _terrain_width := 21
var _terrain_cell := 2.0
var _terrain_min_xz := Vector2.ZERO
var _terrain_wavelength := 16.0
var _terrain_height_amplitude := 1.0
var _terrain_heights := PackedFloat32Array()
var _terrain_min_height := 0.0
var _terrain_max_height := 0.0
var _terrain_heightmap: ImageTexture = null
var _terrain_mesh_node: MeshInstance3D = null
var _sat_terrain_meshes: Dictionary = {}
var _sun_elevation := -50.0
var _sun_azimuth := -30.0
var _sun_light: DirectionalLight3D
var _shadow_lights: Array[OmniLight3D] = []
var _avatars: Array[Node3D] = []
var _avatar_players: Array = []
var _avatar_base_positions: PackedVector3Array = PackedVector3Array()
var _avatar_base_yaws: PackedFloat32Array = PackedFloat32Array()
var _avatar_yaw_deg := 0.0
var _avatar_yaw_step_deg := 0.0
var _avatar_spin_deg_s := 0.0
# SAT shadow prototype (opt-in, --sat=1). Harness-side ground quads that sample
# the offline-baked silhouette atlases; not engine code.
var _sat := false
var _sat_dir := "res://sat/out"
var _sat_rep := "bc4"
var _sat_softness_px := 2.3
var _sat_soft_mode := 0
var _sat_opacity := 0.8
var _sat_opacity_arg := -1.0
var _sat_lods := false
var _sat_lod_tiles: Array[int] = [256, 128, 64, 32]
# SAT shadow LOD configuration lives in the engine (Engine.get_sat_shadow_lod_*).
# CLI flags below only override engine settings for this run.
var _sat_lod_distances_arg := PackedFloat32Array()
var _sat_shadow_map_arg := PackedInt32Array()
var _sat_shadow_map_given := false
var _sat_lod_tints_arg := PackedColorArray()
var _sat_lod_tints_given := false
var _sat_lod_tint_enabled_arg := -1
var _sat_hysteresis_arg := -1.0
var _sat_hybrid := false
var _sat_hybrid_hysteresis_arg := -1.0
var _sat_use_rects := true
var _sat_cpu_update := false
var _sat_draw := true
var _sat_freeze := false
var _sat_limit := -1
var _sat_plain := false
var _sat_light_dir := Vector3.DOWN
var _sat_defs: Array = []
var _sat_shader: Shader
var _sat_model_slots := 1
var _sat_lod_count := 1
var _sat_loaded_atlas_bytes := 0
var _sat_used_summary := ""
var _sat_ref_player: AnimationPlayer
var _sat_ref_phase0 := 0.0
var _sat_entries: Array = []
var _sat_materials: Array[ShaderMaterial] = []
var _sat_last_cam_pos := Vector3.ZERO
var _sat_last_rebuild_usec := 0
var _sat_last_scan_usec := 0
var _sat_last_rebuild_log_usec := 0
var _sat_rebuild_count := 0
var _sat_avatar_inv_basis: Array[Basis] = []
var _sat_avatar_geometry: Array = []
var _sat_avatar_ax := PackedVector3Array()
var _sat_avatar_az := PackedVector3Array()
var _sat_avatar_origin := PackedVector3Array()

# Interactive camera/sun state. Input handlers only change these on real user
# input, so automated benchmark runs (which send none) keep the original camera
# transform, sun orientation and SAT classification exactly.
const CAM_LOOK_SENS := 0.005
const CAM_PAN_SENS := 0.0015
const CAM_ORBIT_MIN_DIST := 0.5
const CAM_ORBIT_MAX_DIST := 5000.0
const CAM_MIN_HEIGHT := 0.25
const SUN_PITCH_HIGH := -88.0
const SUN_PITCH_LOW := -5.0
var _cam_focus := Vector3.ZERO
var _cam_home_transform := Transform3D()
var _cam_home_focus := Vector3.ZERO
var _cam_drag_left := false
var _cam_drag_right := false
var _cam_drag_pan := false
var _cam_key_forward := false
var _cam_key_back := false
var _cam_key_left := false
var _cam_key_right := false
var _cam_key_yaw_left := false
var _cam_key_yaw_right := false
var _cam_key_elev_up := false
var _cam_key_elev_down := false
var _cam_key_fast := false
var _sun_key_left := false
var _sun_key_right := false
var _sun_key_up := false
var _sun_key_down := false
var _sun_home_pitch := -50.0
var _sun_home_azimuth := -30.0
var _sun_auto_orbit := false
var _sun_auto_orbit_speed := 20.0
var _sun_tilt_speed := 0.0
var _cam_auto_orbit_speed := 0.0
var _input_selftest := false
var _selftest_start_usec := 0
var _selftest_step := 0
var _selftest_actions: Array = []
var _selftest_home_cam := Vector3.ZERO
var _selftest_home_focus := Vector3.ZERO
var _selftest_home_sun := Vector2.ZERO
var _sat_avatar_entry := PackedInt32Array()
var _sat_avatar_row := PackedInt32Array()
var _sat_avatar_radius := PackedFloat32Array()
var _sat_avatar_rect: Array = []
var _sat_avatar_phase := PackedFloat32Array()
var _anim_change_start_usec := 0
var _anim_change_step := 0
var _anim_change_failures := 0
var _anim_change_checks := 0
var _anim_change_pause_phase := -1.0
var _anim_change_done := false
var _clip_change_target := ""
var _clip_change_time := 0.5
var _clip_change_done := false
var _sat_clock := 0.0
var _sat_slider: HSlider
var _sat_softness_slider: HSlider
var _sat_softness_label: Label
var _sat_tint_palette: ImageTexture
# Packed/BC4 atlas prewarm + incremental rebuild state.
var _sat_prewarm := true
var _sat_use_dds := true
var _sat_prewarm_mutex := Mutex.new()
var _sat_prewarm_images := {}
var _sat_prewarm_tasks: Array[int] = []
var _sat_pending_uploads: Array[int] = []
var _sat_stream_preload_cache: Dictionary = {}
var _sat_stream_pending: Array = []
var _sat_stream_pending_keys: Dictionary = {}
var _sat_stream_ready: Dictionary = {}
var _sat_stream_clips: Dictionary = {}
var _sat_stream_hit_count := 0
var _sat_prewarm_start_usec := 0
var _sat_prewarm_done_logged := false
var _sat_uploaded_count := 0
var _sat_current_phase_offset := 0.0
var _sat_applied_phase_offset := -1.0
var _sat_scan_row := PackedInt32Array()
var _sat_scan_radius := PackedFloat32Array()
var _sat_scan_rect: Array = []
var _sat_pending_camera_rebuild := false
var _sat_pending_transform_scan := false
var _sat_last_rotate_log_row := -9999
var _sat_last_rotate_log_entry := -9999
var _sat_last_scan_ms := 0.0
var _sat_last_resolve_ms := 0.0
var _sat_last_surface_ms := 0.0
var _sat_last_assign_ms := 0.0
var _sat_last_toggle_ms := 0.0
var _sat_last_rebuild_ms := 0.0
var _sat_last_rebuild_had_transforms := false
var _sat_changed_slots := 0
var _sat_upload_regions := 0
var _sat_scan_count := 0
var _sat_last_update_ms := 0.0
var _sat_custom_aabb := AABB()
# Engine shadow LOD config cache. Each shadow LOD level is a native/atlas
# mapping; tiers with atlas index < 0 use real engine directional shadows.
var _sat_tier_count := 1
var _sat_atlas_map := PackedInt32Array()
var _sat_tier_distances := PackedFloat32Array()
var _sat_hysteresis := 0.15
var _sat_tint_enabled := false
var _sat_tint_tier_by_atlas := PackedInt32Array()
var _sat_tier_counts := PackedInt32Array()
var _sat_entry_counts: Array[int] = []
var _sat_config_dirty := false
var _sat_avatar_tier := PackedInt32Array()
var _sat_avatar_real_state := PackedInt32Array()
var _sat_real_count := 0
var _sat_shadow_toggle_count := 0
var _sat_boundary_sliders: Array[HSlider] = []
var _sat_boundary_labels: Array[Label] = []
var _sat_tint_check: CheckBox
var _sat_hud_built := false
var _disable_cast_shadow := false
var _cast_shadow_disabled_count := 0
var _move_time := 0.0
var _count := 100
var _use_models := 4
var _auto_quit := false
var _profile_enabled := false
var _profile_max_nodes := 250
var _profile_min_total_us := 0.0
var _gpu_txn_enabled := false
var _gpu_txn_detail := true
var _gpu_txn_events := 0
var _gpu_txn_resources := false
var _gpu_txn_profiler: Object = null
var _shot_path := ""
var _hud_visible := true
var _arm_label := ""
var _trace_setup := false
var _trace_wait := 0.0
var _gpi_simd := true
var _sample_seconds := SAMPLE_SECONDS
var _sample_seconds_explicit := false
var _flyby := false
var _flyby_camera: Camera3D
var _flyby_home_transform := Transform3D()
var _flyby_center := Vector3(0.0, 0.8, 0.0)
var _cam_scale := 1.0
var _flyby_next_log_time := 0.0
var _flyby_progress := 0.0
var _flyby_phase := "top_settle"
var _flyby_zoom := 1.0
var _flyby_azimuth := 0.0
var _flyby_radius := 0.0
var _flyby_height := 0.0
var _flyby_angular_speed := 0.0
var _flyby_spiral_s := 0.0
var _flyby_settle_seconds := FLYBY_SETTLE_SECONDS
var _flyby_descent_seconds := FLYBY_DESCENT_SECONDS
var _flyby_closeup_seconds := FLYBY_CLOSEUP_SECONDS
var _flyby_ascent_seconds := FLYBY_ASCENT_SECONDS
var _flyby_motion_seconds := FLYBY_DESCENT_SECONDS + FLYBY_CLOSEUP_SECONDS + FLYBY_ASCENT_SECONDS
var _flyby_phase_frames: Dictionary = {}
var _flyby_phase_samples: Dictionary = {}
var _flyby_timeline_enabled := true
var _flyby_last_sampled_phase := ""
var _flyby_frame_trace_path := ""
var _flyby_trace_records: Array = []
var _gdr_budget_switch_at_frame := 0
var _gdr_budget_switch_ms := 0.0
var _gdr_budget_switched := false
var _flyby_record_dir := ""
var _flyby_record_frames := 0
var _flyby_record_start_usec := 0

var _mem_start_sys_ram_used := 0
var _mem_peak_sys_ram_used := 0
var _mem_start_vram_used := 0
var _mem_peak_vram_used := 0
var _mem_peak_texture_used := 0
var _mem_peak_buffer_used := 0
var _mem_start_static_used := 0
var _mem_peak_static_used := 0
var _mem_last_sample_usec := 0
var _mem_samples := 0

var _grid_cols := 10
var _grid_rows := 10
var _grid_max_dim := 18.0

var _reported := false
var _sampling := false
var _warmup_frame_times: Array[float] = []
var _warmup_stable_frames := 0
var _warmup_frames_used := 0
var _warmup_seconds_used := 0.0
var _process_frames := 0
var _first_process_usec := 0
var _last_frame_usec := 0
var _sample_start_usec := 0
var _sample_end_usec := 0
var _sample_start_process_frames := 0
var _sample_start_drawn_frames := 0
var _perf_frames: Array[float] = []
var _process_times_ms: Array[float] = []
var _result_summary := ""

var _hud_window_start_usec := 0
var _hud_window_frames := 0
var _hud_fps := 0.0
var _hud_frame_ms := 0.0
var _hud_total_frames := 0

var _instances := 0
var _animated_players := 0
var _skeletons := 0
var _skinned_meshes := 0
var _meshes := 0
var _clips_found: Array[String] = []

var _label: Label


## Entry point: parses options, builds the environment and avatar grid, wires profilers/HUD/SAT, and emits the ready summary.
func _ready() -> void:
	# Uncapped by default; the template registers a timer-paced loop so iteration is
	# production-bound (presentation stays display-bound), and the engine enforces
	# Engine.max_fps per iteration at runtime when ?fpscap=N sets a cap.
	Engine.max_fps = 0
	_trace("ready_begin")
	_parse_options()
	_setup_window_title_and_gpi()
	_trace("options_parsed")
	_compute_grid()
	_configure_profilers()
	_mem_capture_start()
	_build_environment()
	_trace("environment_built")
	var scenes := _load_avatar_scenes()
	var model_slots := _effective_model_slots()
	_trace("scenes_loaded")
	_trace("begin count=%d thread_model=%s workers=%d" % [_count, _thread_model_name(), _worker_count()])
	_spawn_avatars(scenes, model_slots)
	_mem_sample(true)
	_trace("hud_begin")
	_create_hud_label()
	_sat_setup()
	_disable_avatar_shadow_casting_if_requested()
	_print_ready_summary(model_slots)
	_print_anim_lod_ready()


## Sets the window title and resets GPI dispatch statistics for this run.
func _setup_window_title_and_gpi() -> void:
	get_window().title = "Avatar Animation Benchmark - Godot %s" % _godot_version_string()
	if Engine.has_method("reset_gpi_dispatch_stats"):
		Engine.call("reset_gpi_dispatch_stats")


## Enables the RuntimeProfiler and configures the optional GpuTransactionProfiler, printing its readiness line.
func _configure_profilers() -> void:
	var profiler = Engine.get_singleton("RuntimeProfiler") if Engine.has_singleton("RuntimeProfiler") else null
	if profiler != null:
		profiler.set_enabled(_profile_enabled)
	if not Engine.has_singleton("GpuTransactionProfiler"):
		if _gpu_txn_enabled:
			print("ANIM_BENCH_GPU_TXN_READY available=0 reason=not_compiled_in")
		return
	_gpu_txn_profiler = Engine.get_singleton("GpuTransactionProfiler")
	if _gpu_txn_profiler == null:
		print("ANIM_BENCH_GPU_TXN_READY available=0 reason=null_singleton")
		return
	# The profiler defaults to enabled in the instrumented build; always
	# set the requested state so gpu_txn=0 is a true profiler-off arm.
	_gpu_txn_profiler.call("set_detail_enabled", _gpu_txn_detail)
	_gpu_txn_profiler.call("set_enabled", _gpu_txn_enabled)
	if not _gpu_txn_enabled:
		return
	var build_kind := "template_debug" if OS.is_debug_build() else "template_release"
	_gpu_txn_profiler.call("set_config_label", "mt-gdscript-bench-%s" % build_kind)
	print("ANIM_BENCH_GPU_TXN_READY available=1 enabled=%s detail=%d build=%s" % [
		str(_gpu_txn_profiler.call("is_enabled")),
		1 if _gpu_txn_detail else 0,
		build_kind,
	])


## Loads every avatar scene listed in MODEL_PATHS, reporting load failures, and returns them in model order.
func _load_avatar_scenes() -> Array[PackedScene]:
	var scenes: Array[PackedScene] = []
	for path in MODEL_PATHS:
		var scene := load(path) as PackedScene
		if scene == null:
			push_error("Failed to load avatar scene: %s" % path)
		scenes.append(scene)
	return scenes


## Returns the number of avatar models to cycle through, clamped to at least one and at most MODEL_PATHS.size().
func _effective_model_slots() -> int:
	var model_slots := mini(_use_models, MODEL_PATHS.size())
	if model_slots < 1:
		return 1
	return model_slots


## Instantiates the grid of avatars using p_scenes/p_model_slots, adds them to the tree and configures their animation players.
func _spawn_avatars(p_scenes: Array[PackedScene], p_model_slots: int) -> void:
	for i in _count:
		var model_index := 0 if p_model_slots == 1 else i % p_model_slots
		var scene := p_scenes[model_index]
		if scene == null:
			continue
		var avatar := scene.instantiate() as Node3D
		if avatar == null:
			continue
		var col := i % _grid_cols
		var row := i / _grid_cols
		var avatar_x := (float(col) - float(_grid_cols - 1) * 0.5) * GRID_SPACING
		var avatar_z := (float(row) - float(_grid_rows - 1) * 0.5) * GRID_SPACING
		var avatar_y := _terrain_height_at(avatar_x, avatar_z) if _terrain_enabled else 0.0
		avatar.position = Vector3(avatar_x, avatar_y, avatar_z)
		var base_yaw := deg_to_rad(_avatar_yaw_deg + float(i) * _avatar_yaw_step_deg)
		avatar.rotation.y = base_yaw
		_trace("add_child_begin i=%d" % i)
		add_child(avatar)
		_trace("add_child_done i=%d" % i)
		_instances += 1
		_avatars.append(avatar)
		_avatar_base_positions.append(avatar.position)
		_avatar_base_yaws.append(base_yaw)
		_configure_avatar(avatar, i)
		_trace("configured i=%d" % i)


## Creates the on-screen HUD label and refreshes its initial text.
func _create_hud_label() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	_label = Label.new()
	_label.position = Vector2(24.0, 20.0)
	_label.add_theme_font_size_override("font_size", 20)
	layer.add_child(_label)
	_label.visible = _hud_visible
	_refresh_label()


## Disables conventional shadow casting on avatar geometry when requested and prints the cast-shadow count.
func _disable_avatar_shadow_casting_if_requested() -> void:
	if _disable_cast_shadow:
		for av in _avatars:
			_sat_disable_avatar_shadows(av)
	print("ANIM_BENCH_CAST_SHADOW disabled_geometries=%d" % _cast_shadow_disabled_count)


## Prints the ANIM_BENCH_READY environment and workload summary line.
func _print_ready_summary(p_model_slots: int) -> void:
	print("ANIM_BENCH_READY method=%s driver=%s adapter=%s threads=%s arm=%s thread_model=%s workers=%d modules=%s atlas=%d bone_batch=%s gpi_simd=%s gdr=%s profiler=%s instances=%d animated=%d skeletons=%d skinned_meshes=%d meshes=%d clip=%s anim=%d shadows=%d lights=%d move=%d models=%d profile=%d profile_nodes=%d" % [
		RenderingServer.get_current_rendering_method(),
		RenderingServer.get_current_rendering_driver_name(),
		RenderingServer.get_video_adapter_name(),
		str(OS.has_feature("threads")),
		_arm_label,
		_thread_model_name(),
		_worker_count(),
		_threading_modules_string(),
		int(ProjectSettings.get_setting("rendering/skinning/skeleton_atlas_mode", 2)),
		str(bool(ProjectSettings.get_setting("rendering/skinning/bone_batch_upload", true))),
		_gpi_simd_state(),
		_gdr_state_string(),
		_profiler_state(),
		_instances,
		_animated_players,
		_skeletons,
		_skinned_meshes,
		_meshes,
		_clip,
		1 if _animate else 0,
		1 if _shadows else 0,
		_lights,
		1 if _move else 0,
		p_model_slots,
		1 if _profile_enabled else 0,
		_profile_max_nodes,
	])


## Prints the ANIM_BENCH_ANIM_LOD_READY summary when the engine exposes GDR animation LOD controls.
func _print_anim_lod_ready() -> void:
	if not Engine.has_method("get_gdr_animation_lod_profile"):
		return
	var lod_enabled := false
	if Engine.has_method("is_gdr_stage_enabled"):
		lod_enabled = bool(Engine.call("is_gdr_stage_enabled", "gpu_animation_lod"))
	print("ANIM_BENCH_ANIM_LOD_READY profile=%s stage_enabled=%s scheduler=%s buckets=%s lod0=%s budget_ms=%.3f min_pose_hz=%.3f flyby=%s sample_seconds=%.3f" % [
		str(Engine.call("get_gdr_animation_lod_profile")),
		str(lod_enabled).to_lower(),
		str(Engine.call("get_gdr_animation_scheduler_mode")) if Engine.has_method("get_gdr_animation_scheduler_mode") else "n/a",
		str(Engine.call("get_gdr_animation_lod_buckets")) if Engine.has_method("get_gdr_animation_lod_buckets") else "n/a",
		str(Engine.call("get_gdr_animation_lod0_policy")) if Engine.has_method("get_gdr_animation_lod0_policy") else "n/a",
		float(Engine.call("get_gdr_animation_lod_budget_ms")) if Engine.has_method("get_gdr_animation_lod_budget_ms") else 0.0,
		float(Engine.call("get_gdr_animation_lod_min_pose_hz")) if Engine.has_method("get_gdr_animation_lod_min_pose_hz") else 0.0,
		str(_flyby).to_lower(),
		_sample_seconds,
	])


## Parses web query and native --key=value options into the harness run configuration.
func _parse_options() -> void:
	var params := _collect_options()
	_parse_animation_options(params)
	_parse_profiler_options(params)
	_parse_sample_and_flyby_options(params)
	_parse_gdr_animation_options(params)
	_parse_sat_options(params)


## Applies animation, clip, sun, camera, crowd and avatar-count options from p_params.
func _parse_animation_options(p_params: Dictionary) -> void:
	if p_params.has("clip"):
		_clip = str(p_params["clip"])
	if p_params.has("anim"):
		_animate = str(p_params["anim"]) != "0"
	if p_params.has("anim_phase"):
		_anim_phase = fposmod(float(str(p_params["anim_phase"])), 1.0)
	if p_params.has("anim_speed"):
		_anim_speed = maxf(0.0, float(str(p_params["anim_speed"])))
	if p_params.has("anim_change_test"):
		_anim_change_test = str(p_params["anim_change_test"]) == "1"
	if p_params.has("clip_change_test"):
		_clip_change_target = str(p_params["clip_change_test"])
	if p_params.has("clip_change_time"):
		_clip_change_time = maxf(0.0, float(str(p_params["clip_change_time"])))
	if p_params.has("shadows"):
		_shadows = str(p_params["shadows"]) == "1"
	if p_params.has("lights"):
		_lights = maxi(0, int(str(p_params["lights"])))
	if p_params.has("sun-elevation"):
		_sun_elevation = float(str(p_params["sun-elevation"]))
	if p_params.has("sun-azimuth"):
		_sun_azimuth = float(str(p_params["sun-azimuth"]))
	if p_params.has("sun_orbit_deg_s"):
		_sun_auto_orbit_speed = float(str(p_params["sun_orbit_deg_s"]))
		_sun_auto_orbit = absf(_sun_auto_orbit_speed) > 0.0001
	if p_params.has("sun_tilt_deg_s"):
		_sun_tilt_speed = float(str(p_params["sun_tilt_deg_s"]))
	if p_params.has("cam_orbit_deg_s"):
		_cam_auto_orbit_speed = float(str(p_params["cam_orbit_deg_s"]))
	if p_params.has("input_selftest"):
		_input_selftest = str(p_params["input_selftest"]) == "1"
	if p_params.has("cam_scale"):
		_cam_scale = maxf(0.001, float(str(p_params["cam_scale"])))
	if p_params.has("move"):
		_move = str(p_params["move"]) == "1"
	if p_params.has("terrain"):
		_terrain_enabled = str(p_params["terrain"]) != "0"
	if p_params.has("terrain_height"):
		_terrain_height_override = maxf(0.0, float(str(p_params["terrain_height"])))
	if p_params.has("terrain_resolution"):
		_terrain_resolution_override = maxi(0, int(str(p_params["terrain_resolution"])))
	if p_params.has("avatar_yaw"):
		_avatar_yaw_deg = float(str(p_params["avatar_yaw"]))
	if p_params.has("avatar_yaw_step"):
		_avatar_yaw_step_deg = float(str(p_params["avatar_yaw_step"]))
	if p_params.has("avatar_spin_deg_s"):
		_avatar_spin_deg_s = float(str(p_params["avatar_spin_deg_s"]))
	if p_params.has("count"):
		_count = maxi(1, int(str(p_params["count"])))
	if p_params.has("models"):
		_use_models = maxi(1, int(str(p_params["models"])))


## Applies profiling, GPU-transaction, capture, HUD and quit options from p_params.
func _parse_profiler_options(p_params: Dictionary) -> void:
	if p_params.has("profile"):
		_profile_enabled = str(p_params["profile"]) != "0"
	if p_params.has("profile_nodes"):
		_profile_max_nodes = maxi(1, int(str(p_params["profile_nodes"])))
	if p_params.has("profile_min_us"):
		_profile_min_total_us = maxf(0.0, float(str(p_params["profile_min_us"])))
	if p_params.has("gpu_txn"):
		_gpu_txn_enabled = str(p_params["gpu_txn"]) != "0"
	if p_params.has("gpu_txn_detail"):
		_gpu_txn_detail = str(p_params["gpu_txn_detail"]) != "0"
	if p_params.has("gpu_txn_events"):
		_gpu_txn_events = maxi(0, int(str(p_params["gpu_txn_events"])))
	if p_params.has("gpu_txn_resources"):
		_gpu_txn_resources = str(p_params["gpu_txn_resources"]) != "0"
	if p_params.has("quit"):
		_auto_quit = str(p_params["quit"]) == "1"
	if p_params.has("fpscap"):
		Engine.max_fps = maxi(0, int(str(p_params["fpscap"])))
	if p_params.has("shot"):
		_shot_path = str(p_params["shot"])
	if p_params.has("hud"):
		_hud_visible = str(p_params["hud"]) != "0"
	if p_params.has("arm"):
		_arm_label = str(p_params["arm"])
	if p_params.has("trace"):
		_trace_setup = str(p_params["trace"]) != "0"
	if p_params.has("trace_wait"):
		_trace_wait = maxf(0.0, float(str(p_params["trace_wait"])))


## Applies sample-window, fly-by and trace options from p_params, including fly-by timing setup.
func _parse_sample_and_flyby_options(p_params: Dictionary) -> void:
	if p_params.has("sample_seconds"):
		_sample_seconds = maxf(0.25, float(str(p_params["sample_seconds"])))
		_sample_seconds_explicit = true
	if p_params.has("flyby"):
		_flyby = str(p_params["flyby"]) != "0"
	if _flyby and not _sample_seconds_explicit:
		_sample_seconds = FLYBY_DEFAULT_SAMPLE_SECONDS
	_configure_flyby_timing()
	if p_params.has("flyby_record"):
		_flyby_record_dir = str(p_params["flyby_record"])
	if p_params.has("flyby_timeline"):
		_flyby_timeline_enabled = str(p_params["flyby_timeline"]) != "0"
	if p_params.has("flyby_frame_trace"):
		_flyby_frame_trace_path = str(p_params["flyby_frame_trace"])


## Applies GDR animation LOD, scheduler, SIMD and directional-shadow engine overrides from p_params.
func _parse_gdr_animation_options(p_params: Dictionary) -> void:
	if p_params.has("gdr_anim_lod_profile") and Engine.has_method("set_gdr_animation_lod_profile"):
		Engine.call("set_gdr_animation_lod_profile", str(p_params["gdr_anim_lod_profile"]))
	if p_params.has("gdr_anim_scheduler") and Engine.has_method("set_gdr_animation_scheduler_mode"):
		Engine.call("set_gdr_animation_scheduler_mode", str(p_params["gdr_anim_scheduler"]))
	if p_params.has("gdr_anim_lod_buckets") and Engine.has_method("set_gdr_animation_lod_buckets"):
		Engine.call("set_gdr_animation_lod_buckets", str(p_params["gdr_anim_lod_buckets"]))
	if p_params.has("gdr_anim_lod_lod0") and Engine.has_method("set_gdr_animation_lod0_policy"):
		Engine.call("set_gdr_animation_lod0_policy", str(p_params["gdr_anim_lod_lod0"]))
	if p_params.has("gdr_anim_lod_budget_ms") and Engine.has_method("set_gdr_animation_lod_budget_ms"):
		Engine.call("set_gdr_animation_lod_budget_ms", float(str(p_params["gdr_anim_lod_budget_ms"])))
	if p_params.has("gdr_anim_lod_min_pose_hz") and Engine.has_method("set_gdr_animation_lod_min_pose_hz"):
		Engine.call("set_gdr_animation_lod_min_pose_hz", float(str(p_params["gdr_anim_lod_min_pose_hz"])))
	if p_params.has("gdr_anim_lod_diagnostics") and Engine.has_method("set_gdr_animation_lod_diagnostics_enabled"):
		Engine.call("set_gdr_animation_lod_diagnostics_enabled", str(p_params["gdr_anim_lod_diagnostics"]) != "0")
	if p_params.has("gdr_anim_lod_budget_switch_frame"):
		_gdr_budget_switch_at_frame = maxi(0, int(str(p_params["gdr_anim_lod_budget_switch_frame"])))
	if p_params.has("gdr_anim_lod_budget_switch_ms"):
		_gdr_budget_switch_ms = maxf(0.0, float(str(p_params["gdr_anim_lod_budget_switch_ms"])))
	if p_params.has("simd"):
		_gpi_simd = str(p_params["simd"]) != "0"
		if Engine.has_method("set_gpi_simd_enabled"):
			Engine.call("set_gpi_simd_enabled", _gpi_simd)
	if p_params.has("gdr") and Engine.has_method("set_gdr_mode"):
		Engine.call("set_gdr_mode", str(p_params["gdr"]))
	if p_params.has("gdr_stage"):
		_apply_gdr_stage_override(str(p_params["gdr_stage"]))
	if p_params.has("dir_shadow") and Engine.has_method("set_gdr_directional_shadow_update"):
		Engine.call("set_gdr_directional_shadow_update", str(p_params["dir_shadow"]) != "0")
	if p_params.has("dir_shadow_interval") and Engine.has_method("set_gdr_directional_shadow_update_interval"):
		Engine.call("set_gdr_directional_shadow_update_interval", int(str(p_params["dir_shadow_interval"])))


## Parses a stage=value GDR stage override and forwards it to the engine when supported.
func _apply_gdr_stage_override(p_spec: String) -> void:
	if not Engine.has_method("set_gdr_stage_override"):
		return
	var eq := p_spec.find("=")
	if eq <= 0:
		return
	Engine.call("set_gdr_stage_override", p_spec.substr(0, eq), p_spec.substr(eq + 1))


## Applies the core and shadow-LOD SAT prototype options from p_params.
func _parse_sat_options(p_params: Dictionary) -> void:
	_parse_sat_core_options(p_params)
	_parse_sat_lod_options(p_params)


## Applies the core SAT switches (enable, asset directory, representation/softness, opacity, LOD enable and tile sizes) from p_params.
func _parse_sat_core_options(p_params: Dictionary) -> void:
	if p_params.has("sat"):
		_sat = str(p_params["sat"]) == "1"
	if p_params.has("sat_dir"):
		_sat_dir = str(p_params["sat_dir"])
	if p_params.has("sat_rep"):
		_sat_rep = str(p_params["sat_rep"]).to_lower()
	if p_params.has("sat_softness"):
		_sat_softness_px = maxf(0.0, float(str(p_params["sat_softness"])))
	if p_params.has("sat_soft_mode"):
		_sat_soft_mode = int(str(p_params["sat_soft_mode"]))
	if p_params.has("sat_opacity"):
		_sat_opacity_arg = clampf(float(str(p_params["sat_opacity"])), 0.0, 1.0)
	if p_params.has("sat_lods"):
		_sat_lods = str(p_params["sat_lods"]) == "1"
	if p_params.has("sat_lod_tiles"):
		var tiles: Array[int] = []
		for tok in str(p_params["sat_lod_tiles"]).split(","):
			tiles.append(int(tok.strip_edges()))
		if not tiles.is_empty():
			_sat_lod_tiles = tiles


## Applies SAT shadow LOD map, boundary, tint, hybrid, update and prewarm options from p_params.
func _parse_sat_lod_options(p_params: Dictionary) -> void:
	if p_params.has("sat_lod_distances"):
		_sat_lod_distances_arg = _parse_sat_distance_tokens(str(p_params["sat_lod_distances"]))
		if _sat_lod_distances_arg.is_empty():
			push_error("Invalid --sat_lod_distances: %s" % str(p_params["sat_lod_distances"]))
	if p_params.has("sat_shadow_map") or p_params.has("sat_lod_atlas_map"):
		var map_text := str(p_params["sat_shadow_map"]) if p_params.has("sat_shadow_map") else str(p_params["sat_lod_atlas_map"])
		var parsed_map := _parse_sat_map_tokens(map_text)
		if parsed_map.is_empty():
			push_error("Invalid --sat_shadow_map: %s" % map_text)
		else:
			_sat_shadow_map_arg = parsed_map
			_sat_shadow_map_given = true
	if p_params.has("sat_lod_tints"):
		var parsed_tints := _parse_sat_tint_tokens(str(p_params["sat_lod_tints"]))
		if parsed_tints.is_empty():
			push_error("Invalid --sat_lod_tints: %s" % str(p_params["sat_lod_tints"]))
		else:
			_sat_lod_tints_arg = parsed_tints
			_sat_lod_tints_given = true
	if p_params.has("sat_lod_tint_enabled") or p_params.has("sat_debug_tint"):
		var tint_text := str(p_params["sat_lod_tint_enabled"]) if p_params.has("sat_lod_tint_enabled") else str(p_params["sat_debug_tint"])
		_sat_lod_tint_enabled_arg = 1 if (tint_text == "1" or tint_text.to_lower() == "true") else 0
	if p_params.has("sat_hysteresis"):
		_sat_hysteresis_arg = clampf(float(str(p_params["sat_hysteresis"])), 0.0, 0.5)
	if p_params.has("sat_use_rects"):
		_sat_use_rects = str(p_params["sat_use_rects"]) != "0"
	if p_params.has("sat_cpu_update"):
		_sat_cpu_update = str(p_params["sat_cpu_update"]) == "1"
	if p_params.has("disable_avatar_cast_shadow"):
		_disable_cast_shadow = str(p_params["disable_avatar_cast_shadow"]) == "1"
	if p_params.has("sat_draw"):
		_sat_draw = str(p_params["sat_draw"]) != "0"
	if p_params.has("sat_freeze"):
		_sat_freeze = str(p_params["sat_freeze"]) == "1"
	if p_params.has("sat_limit"):
		_sat_limit = int(str(p_params["sat_limit"]))
	if p_params.has("sat_plain"):
		_sat_plain = str(p_params["sat_plain"]) == "1"
	if p_params.has("sat_prewarm"):
		_sat_prewarm = str(p_params["sat_prewarm"]) != "0"
	if p_params.has("sat_dds"):
		_sat_use_dds = str(p_params["sat_dds"]) != "0"
	if p_params.has("sat_hybrid"):
		_sat_hybrid = str(p_params["sat_hybrid"]) == "1"
	if p_params.has("sat_hybrid_hysteresis"):
		_sat_hybrid_hysteresis_arg = clampf(float(str(p_params["sat_hybrid_hysteresis"])), 0.0, 0.5)


## Parses comma-separated positive distance boundaries in metres, returning an empty array on invalid input.
func _parse_sat_distance_tokens(p_text: String) -> PackedFloat32Array:
	# Parses comma-separated positive distance boundaries in metres. Returns an
	# empty array on any invalid token so callers can report a single error.
	var result := PackedFloat32Array()
	for raw_tok in p_text.split(","):
		var tok := raw_tok.strip_edges()
		if not tok.is_valid_float():
			return PackedFloat32Array()
		var value := float(tok)
		if not (value > 0.0):
			return PackedFloat32Array()
		result.append(value)
	return result


## Parses comma-separated shadow LOD mappings (native/engine/-1 or non-negative atlas LOD index), returning an empty array on invalid input.
func _parse_sat_map_tokens(p_text: String) -> PackedInt32Array:
	# Parses comma-separated shadow LOD mappings: native/-1 for engine shadows,
	# or a non-negative atlas LOD index.
	var result := PackedInt32Array()
	for raw_tok in p_text.split(","):
		var tok := raw_tok.strip_edges().to_lower()
		if tok == "native" or tok == "engine" or tok == "-1":
			result.append(-1)
		elif tok.is_valid_int() and int(tok) >= 0:
			result.append(int(tok))
		else:
			return PackedInt32Array()
	return result


## Parses comma-separated hex colours (RRGGBB/RRGGBBAA, optional #), returning an empty array on invalid input.
func _parse_sat_tint_tokens(p_text: String) -> PackedColorArray:
	# Parses comma-separated hex colours (RRGGBB / RRGGBBAA, optional '#').
	var result := PackedColorArray()
	for raw_tok in p_text.split(","):
		var tok := raw_tok.strip_edges()
		if tok.is_empty():
			return PackedColorArray()
		if not tok.begins_with("#"):
			tok = "#" + tok
		if not Color.html_is_valid(tok):
			return PackedColorArray()
		result.append(Color.html(tok))
	return result


## Computes grid columns, rows and maximum extent for the requested avatar count.
func _compute_grid() -> void:
	_grid_cols = int(ceil(sqrt(float(_count))))
	if _grid_cols < 1:
		_grid_cols = 1
	_grid_rows = int(ceil(float(_count) / float(_grid_cols)))
	_grid_max_dim = maxf(float(_grid_cols), float(_grid_rows)) * GRID_SPACING


## Collects option key/value pairs from the browser location query and native --key=value user arguments.
func _collect_options() -> Dictionary:
	var params := {}
	var query := ""
	if OS.has_feature("web") and Engine.has_singleton("JavaScriptBridge"):
		var jb = Engine.get_singleton("JavaScriptBridge")
		if jb != null:
			query = str(jb.call("eval", "location.search", true))
	if query.begins_with("?"):
		query = query.substr(1)
	if not query.is_empty():
		for pair in query.split("&"):
			if pair.is_empty():
				continue
			var parts := pair.split("=", true, 1)
			params[parts[0].uri_decode()] = parts[1].uri_decode() if parts.size() > 1 else ""
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--") and arg.contains("="):
			var pair := arg.substr(2)
			var parts := pair.split("=", true, 1)
			params[parts[0]] = parts[1] if parts.size() > 1 else ""
	return params


## Builds the world environment, optional terrain or flat ground, camera, sun and ring lights.
func _build_environment() -> void:
	_build_world_environment()
	if _terrain_enabled:
		_build_terrain()
	_build_camera()
	_build_sun()
	if not _terrain_enabled:
		_build_ground()
	_build_lights()


## Adds the WorldEnvironment with the benchmark's fixed background, ambient and tonemap settings.
func _build_world_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.035, 0.05, 0.08)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.55, 0.65, 0.85)
	env.ambient_light_energy = 0.55
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	world_env.environment = env
	add_child(world_env)


## Creates the main camera framed to the grid scale and initialises the fly-by/camera home state.
func _build_camera() -> void:
	# Scale the framing with the grid. The constants reproduce the original
	# 100-avatar camera exactly (max_dim = 18 -> y = 11.5, z = 17.5).
	var camera := Camera3D.new()
	camera.fov = 50.0
	add_child(camera)
	camera.look_at_from_position(
		Vector3(0.0, _grid_max_dim * 0.638889, _grid_max_dim * 0.972222) * _cam_scale,
		_flyby_center,
		Vector3.UP
	)
	camera.current = true
	_flyby_camera = camera
	_flyby_home_transform = camera.transform
	_cam_focus = _flyby_center
	_cam_home_focus = _flyby_center
	_cam_home_transform = _flyby_home_transform
	_flyby_zoom = 1.0
	_flyby_azimuth = 0.0
	_flyby_progress = 0.0
	_flyby_phase = "top_settle"
	_flyby_radius = 0.0
	_flyby_height = 0.0
	_flyby_angular_speed = 0.0
	_flyby_spiral_s = 0.0


## Creates the directional sun with the configured pitch/azimuth and records its home orientation.
func _build_sun() -> void:
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(_sun_elevation, _sun_azimuth, 0.0)
	sun.light_energy = 1.3
	sun.shadow_enabled = _shadows
	add_child(sun)
	_sun_light = sun
	_sun_home_pitch = _sun_elevation
	_sun_home_azimuth = _sun_azimuth


## Generates the procedural heightfield terrain mesh and the GPU heightmap used by SAT shadows.
func _build_terrain() -> void:
	_terrain_size = maxf(24.0, _grid_max_dim * TERRAIN_EXTENT_FACTOR)
	var wanted_resolution := _terrain_resolution_override if _terrain_resolution_override > 0 else int(round(_terrain_size / TERRAIN_TARGET_CELL_METERS))
	_terrain_resolution = clampi(wanted_resolution, TERRAIN_MIN_RESOLUTION, TERRAIN_MAX_RESOLUTION)
	_terrain_width = _terrain_resolution + 1
	_terrain_cell = _terrain_size / float(_terrain_resolution)
	_terrain_min_xz = Vector2(-_terrain_size * 0.5, -_terrain_size * 0.5)
	_terrain_wavelength = clampf(_terrain_size * 0.5, 16.0, 90.0)
	_terrain_height_amplitude = _terrain_height_override if _terrain_height_override >= 0.0 else clampf(_terrain_size * TERRAIN_HEIGHT_FRACTION, TERRAIN_MIN_HEIGHT_METERS, TERRAIN_MAX_HEIGHT_METERS)
	var center_offset := _terrain_raw_height(0.0, 0.0)
	_terrain_heights.resize(_terrain_width * _terrain_width)
	_terrain_min_height = 0.0
	_terrain_max_height = 0.0
	for iz in _terrain_width:
		var z := _terrain_min_xz.y + float(iz) * _terrain_cell
		var row := iz * _terrain_width
		for ix in _terrain_width:
			var x := _terrain_min_xz.x + float(ix) * _terrain_cell
			var h := _terrain_raw_height(x, z) - center_offset
			_terrain_heights[row + ix] = h
			_terrain_min_height = minf(_terrain_min_height, h)
			_terrain_max_height = maxf(_terrain_max_height, h)
	_terrain_heightmap = _terrain_make_heightmap()
	_terrain_mesh_node = _terrain_build_mesh()
	add_child(_terrain_mesh_node)
	add_child(_terrain_build_under_plane())
	print("ANIM_BENCH_TERRAIN_READY enabled=1 size=%.2f resolution=%d cell=%.3f amplitude=%.2f min_y=%.2f max_y=%.2f mesh_triangles=%d heightmap=%dx%d" % [
		_terrain_size, _terrain_resolution, _terrain_cell, _terrain_height_amplitude,
		_terrain_min_height, _terrain_max_height, _terrain_resolution * _terrain_resolution * 2,
		_terrain_width, _terrain_width,
	])


## Deterministic analytic terrain height before subtracting the centre so world origin stays at y=0.
func _terrain_raw_height(p_x: float, p_z: float) -> float:
	var k1 := TAU / _terrain_wavelength
	var k2 := k1 * 1.9
	var k3 := k1 * 3.4
	var h := 0.55 * sin(k1 * p_x + 0.4) * cos(k1 * 0.91 * p_z - 0.7)
	h += 0.30 * sin(k2 * (0.8 * p_x + 0.6 * p_z) + 1.2)
	h += 0.15 * cos(k3 * (0.5 * p_x - 0.86 * p_z) + 0.1)
	return h * _terrain_height_amplitude


## Exact triangle-interpolated height at a world XZ point, matching the generated terrain mesh and shader.
func _terrain_height_at(p_x: float, p_z: float) -> float:
	if not _terrain_enabled or _terrain_heights.is_empty():
		return 0.0
	var gx := clampf((p_x - _terrain_min_xz.x) / _terrain_cell, 0.0, float(_terrain_resolution))
	var gz := clampf((p_z - _terrain_min_xz.y) / _terrain_cell, 0.0, float(_terrain_resolution))
	var x0 := int(floor(gx))
	var z0 := int(floor(gz))
	var tx := gx - float(x0)
	var tz := gz - float(z0)
	var x1 := mini(x0 + 1, _terrain_resolution)
	var z1 := mini(z0 + 1, _terrain_resolution)
	var row0 := z0 * _terrain_width
	var row1 := z1 * _terrain_width
	var h00 := _terrain_heights[row0 + x0]
	var h10 := _terrain_heights[row0 + x1]
	var h01 := _terrain_heights[row1 + x0]
	var h11 := _terrain_heights[row1 + x1]
	if tx >= tz:
		return h00 + tx * (h10 - h00) + tz * (h11 - h10)
	return h00 + tx * (h11 - h01) + tz * (h01 - h00)


## Packs the terrain vertex heights into an RGBAF heightmap texture for the SAT vertex shader.
func _terrain_make_heightmap() -> ImageTexture:
	var width := _terrain_width
	var data := PackedFloat32Array()
	data.resize(width * width * 4)
	for i in width * width:
		data[i * 4] = _terrain_heights[i]
	var data_bytes := data.to_byte_array()
	var image := Image.create_from_data(width, width, false, Image.FORMAT_RGBAF, data_bytes)
	return ImageTexture.create_from_image(image)


## Builds the terrain mesh with colour-by-height/slope shading and the exact SAT shadow triangulation.
func _terrain_build_mesh() -> MeshInstance3D:
	var width := _terrain_width
	var resolution := _terrain_resolution
	var vertex_count := width * width
	var vertices := PackedVector3Array()
	vertices.resize(vertex_count)
	var normals := PackedVector3Array()
	normals.resize(vertex_count)
	var colors := PackedColorArray()
	colors.resize(vertex_count)
	var height_span := maxf(0.001, _terrain_max_height - _terrain_min_height)
	for iz in width:
		var z := _terrain_min_xz.y + float(iz) * _terrain_cell
		for ix in width:
			var x := _terrain_min_xz.x + float(ix) * _terrain_cell
			var idx := iz * width + ix
			var h := _terrain_heights[idx]
			vertices[idx] = Vector3(x, h, z)
			var xm := maxi(ix - 1, 0)
			var xp := mini(ix + 1, resolution)
			var zm := maxi(iz - 1, 0)
			var zp := mini(iz + 1, resolution)
			var dx := float(xp - xm) * _terrain_cell
			var dz := float(zp - zm) * _terrain_cell
			var dhdx := (_terrain_heights[iz * width + xp] - _terrain_heights[iz * width + xm]) / maxf(dx, 0.001)
			var dhdz := (_terrain_heights[zp * width + ix] - _terrain_heights[zm * width + ix]) / maxf(dz, 0.001)
			var normal := Vector3(-dhdx, 1.0, -dhdz).normalized()
			normals[idx] = normal
			var height_t := clampf((h - _terrain_min_height) / height_span, 0.0, 1.0)
			var grass := Color(0.16, 0.31, 0.16).lerp(Color(0.36, 0.45, 0.2), height_t)
			var rock := Color(0.43, 0.4, 0.35)
			var rock_amount := clampf((1.0 - normal.y) * 3.0, 0.0, 1.0)
			colors[idx] = grass.lerp(rock, rock_amount)
	var indices := PackedInt32Array()
	indices.resize(resolution * resolution * 6)
	var cursor := 0
	for iz in resolution:
		for ix in resolution:
			var v00 := iz * width + ix
			var v10 := v00 + 1
			var v01 := v00 + width
			var v11 := v01 + 1
			indices[cursor] = v00
			indices[cursor + 1] = v01
			indices[cursor + 2] = v11
			indices[cursor + 3] = v00
			indices[cursor + 4] = v11
			indices[cursor + 5] = v10
			cursor += 6
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var material := StandardMaterial3D.new()
	material.vertex_color_use_as_albedo = true
	material.roughness = 0.92
	material.metallic = 0.0
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	material.shading_mode = BaseMaterial3D.SHADING_MODE_PER_PIXEL
	var node := MeshInstance3D.new()
	node.name = "Terrain"
	node.mesh = mesh
	node.material_override = material
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	return node


## Adds a flat coloured plane under the terrain extending past every edge so shadows that
## leak beyond the terrain mesh are visible against it.
func _terrain_build_under_plane() -> MeshInstance3D:
	var plane := PlaneMesh.new()
	plane.size = Vector2(_terrain_size * 2.4, _terrain_size * 2.4)
	var material := StandardMaterial3D.new()
	material.albedo_color = Color(0.33, 0.2, 0.14)
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	var node := MeshInstance3D.new()
	node.name = "TerrainUnderPlane"
	node.mesh = plane
	node.material_override = material
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	node.position = Vector3(0.0, _terrain_min_height - 0.05, 0.0)
	return node


## Adds the ground plane sized to the avatar grid.
func _build_ground() -> void:
	var ground_size := maxf(40.0, _grid_max_dim * 2.2)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(ground_size, ground_size)
	ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.albedo_color = Color(0.16, 0.18, 0.2)
	ground_material.metallic = 0.1
	ground_material.roughness = 0.85
	ground.material_override = ground_material
	add_child(ground)


## Builds the optional ring of shadow-casting OmniLight3D lights (--lights=N).
func _build_lights() -> void:
	# Optional shadow-casting omni lights around the crowd (lights=N, default 0).
	# With shadows=1 each light adds a light's shadow passes, so clustered
	# lighting and multiple shadow maps are exercised; default-off arms unchanged.
	if _lights <= 0:
		return
	var ring_radius := maxf(4.0, _grid_max_dim * 0.55)
	var light_height := maxf(3.5, _grid_max_dim * 0.22)
	for i in _lights:
		var light := OmniLight3D.new()
		var angle := TAU * float(i) / float(_lights)
		light.position = Vector3(sin(angle) * ring_radius, light_height, cos(angle) * ring_radius)
		light.omni_range = maxf(8.0, _grid_max_dim * 1.25)
		light.omni_attenuation = 1.0
		light.light_energy = 2.0
		light.light_color = Color(1.0, 0.86, 0.68).lerp(Color(0.68, 0.82, 1.0), float(i % 2))
		light.shadow_enabled = _shadows
		add_child(light)
		_shadow_lights.append(light)


## Applies optional per-frame crowd motion or in-place avatar spin for moving-root/transform benchmarking.
func _update_moving_crowd(p_dt: float) -> void:
	# Optional moving-root crowd (move=1, default 0). Every avatar root gets a
	# position + rotation write every frame to reproduce the moving-instance
	# AABB/dirty/layout cache churn the fixed-grid benchmark never exercises.
	# avatar_spin_deg_s rotates every root in place instead (no translation);
	# SAT handles both because it refreshes cached avatar transforms at scan
	# cadence and rebuilds affected shadow rows/quads.
	if _avatars.is_empty():
		return
	var spinning := absf(_avatar_spin_deg_s) > 0.0001
	if not _move and not spinning:
		return
	_move_time += p_dt
	var amplitude := GRID_SPACING * 0.45
	var angular_speed := 1.35
	var spin_rad := deg_to_rad(_avatar_spin_deg_s) * _move_time
	for i in _avatars.size():
		var avatar := _avatars[i]
		if _move:
			var base := _avatar_base_positions[i]
			var phase := float(i) * 0.137
			var angle := _move_time * angular_speed + phase
			var move_x := base.x + sin(angle) * amplitude
			var move_z := base.z + cos(angle * 0.83 + phase) * amplitude
			var move_y := _terrain_height_at(move_x, move_z) if _terrain_enabled else base.y
			avatar.position = Vector3(move_x, move_y, move_z)
			avatar.rotation.y = angle * 0.5
		else:
			avatar.rotation.y = _avatar_base_yaws[i] + spin_rad


# --- Interactive camera and sun controls (opt-in by user input) ------------
# No code here runs any work unless a key/mouse button is held or a scripted
# sun-orbit/tilt option is active, so benchmark runs are unaffected.

## Clears held input state when the window or application loses focus.
func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_WINDOW_FOCUS_OUT or what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		_clear_input_state()


## Waits for outstanding SAT prewarm worker tasks so WorkerThreadPool is left clean on quit.
func _exit_tree() -> void:
	# Wait for outstanding atlas prewarm tasks so WorkerThreadPool is left
	# clean when the demo quits (native only; the harness is Forward+ only).
	for entry in _sat_defs:
		if entry is Dictionary:
			var task_id := int((entry as Dictionary).get("task_id", -1))
			if task_id >= 0:
				WorkerThreadPool.wait_for_task_completion(task_id)
				(entry as Dictionary)["task_id"] = -1


## Resets all held camera/sun key and drag state.
func _clear_input_state() -> void:
	# Drops held keys/drags after focus loss so a missed key-up cannot stick.
	_cam_drag_left = false
	_cam_drag_right = false
	_cam_drag_pan = false
	_cam_key_forward = false
	_cam_key_back = false
	_cam_key_left = false
	_cam_key_right = false
	_cam_key_yaw_left = false
	_cam_key_yaw_right = false
	_cam_key_elev_up = false
	_cam_key_elev_down = false
	_cam_key_fast = false
	_sun_key_left = false
	_sun_key_right = false
	_sun_key_up = false
	_sun_key_down = false


## Updates a camera movement/yaw/elevation key state; returns whether the key code was consumed.
func _set_move_key(p_code: int, p_pressed: bool) -> bool:
	match p_code:
		KEY_W: _cam_key_forward = p_pressed
		KEY_S: _cam_key_back = p_pressed
		KEY_A: _cam_key_left = p_pressed
		KEY_D: _cam_key_right = p_pressed
		KEY_Q: _cam_key_yaw_left = p_pressed
		KEY_E: _cam_key_yaw_right = p_pressed
		KEY_R: _cam_key_elev_up = p_pressed
		KEY_F: _cam_key_elev_down = p_pressed
		_: return false
	return true


## Updates a sun azimuth/elevation key state; returns whether the key code was consumed.
func _set_sun_key(p_code: int, p_pressed: bool) -> bool:
	match p_code:
		KEY_LEFT: _sun_key_left = p_pressed
		KEY_RIGHT: _sun_key_right = p_pressed
		KEY_UP: _sun_key_up = p_pressed
		KEY_DOWN: _sun_key_down = p_pressed
		_: return false
	return true


## Maps key press/release events to camera/sun controls; returns whether the event was consumed.
func _handle_key_event(p_key: InputEventKey) -> bool:
	# Maps key press/release to camera/sun state; returns true when consumed.
	var code := p_key.keycode
	if code == 0:
		code = p_key.physical_keycode
	if code == KEY_SHIFT:
		_cam_key_fast = p_key.pressed
		return true
	if not p_key.pressed:
		var released_move := _set_move_key(code, false)
		var released_sun := _set_sun_key(code, false)
		return released_move or released_sun
	if p_key.echo:
		return _cam_key_is_control(code)
	var handled := _set_move_key(code, true)
	handled = _set_sun_key(code, true) or handled
	match code:
		KEY_HOME:
			if not _flyby:
				_cam_reset()
			handled = true
		KEY_G:
			_sun_reset()
			handled = true
		KEY_L:
			_sun_auto_orbit = not _sun_auto_orbit
			handled = true
		KEY_F1:
			if _sat:
				_sat_set_tint_enabled(not _sat_tint_enabled)
			handled = true
		KEY_ESCAPE:
			_clear_input_state()
			handled = true
	return handled


## Returns true when p_code is a camera/sun control key tracked during key echo.
func _cam_key_is_control(p_code: int) -> bool:
	match p_code:
		KEY_W, KEY_S, KEY_A, KEY_D, KEY_Q, KEY_E, KEY_R, KEY_F, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN:
			return true
		_:
			return false


## Routes mouse-button, mouse-motion and key input to the interactive camera/sun controls.
func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP:
			if mb.pressed and not _flyby:
				_cam_zoom(0.9)
			return
		if mb.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			if mb.pressed and not _flyby:
				_cam_zoom(1.1)
			return
		if _flyby:
			return
		if mb.button_index == MOUSE_BUTTON_LEFT:
			_cam_drag_left = mb.pressed
		elif mb.button_index == MOUSE_BUTTON_RIGHT:
			_cam_drag_right = mb.pressed
		elif mb.button_index == MOUSE_BUTTON_MIDDLE:
			_cam_drag_pan = mb.pressed
	elif event is InputEventMouseMotion:
		var mm := event as InputEventMouseMotion
		if _flyby or mm.relative == Vector2.ZERO:
			return
		if _cam_drag_pan or (_cam_drag_right and _cam_key_fast):
			_cam_pan(mm.relative.x, mm.relative.y)
		elif _cam_drag_left or _cam_drag_right:
			_cam_orbit(mm.relative.x, mm.relative.y)
	elif event is InputEventKey:
		if _handle_key_event(event as InputEventKey):
			get_viewport().set_input_as_handled()


## Initialises the scripted input-self-test timeline and home-state snapshots.
func _selftest_init() -> void:
	# Builds the scripted input sequence: sun orbit toggle, held arrow keys,
	# Q/E yaw, R/F elevation, right-drag orbit, wheel zoom, held W move, then
	# Home/G reset checks.
	_selftest_home_cam = _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	_selftest_home_focus = _cam_focus
	_selftest_home_sun = Vector2(_sun_elevation, _sun_azimuth)
	_selftest_actions = [
		{ "t": 0.03, "kind": "key", "code": KEY_L, "pressed": true, "label": "key_L_down" },
		{ "t": 0.06, "kind": "key", "code": KEY_L, "pressed": false, "label": "key_L_up" },
		{ "t": 0.25, "kind": "key", "code": KEY_L, "pressed": true, "label": "key_L_down2" },
		{ "t": 0.28, "kind": "key", "code": KEY_L, "pressed": false, "label": "key_L_up2" },
		{ "t": 0.32, "kind": "key", "code": KEY_RIGHT, "pressed": true, "label": "key_right_down" },
		{ "t": 0.46, "kind": "key", "code": KEY_RIGHT, "pressed": false, "label": "key_right_up" },
		{ "t": 0.48, "kind": "key", "code": KEY_UP, "pressed": true, "label": "key_up_down" },
		{ "t": 0.62, "kind": "key", "code": KEY_UP, "pressed": false, "label": "key_up_up" },
		{ "t": 0.64, "kind": "key", "code": KEY_Q, "pressed": true, "label": "key_q_down" },
		{ "t": 0.74, "kind": "key", "code": KEY_Q, "pressed": false, "label": "key_q_up" },
		{ "t": 0.76, "kind": "key", "code": KEY_E, "pressed": true, "label": "key_e_down" },
		{ "t": 0.86, "kind": "key", "code": KEY_E, "pressed": false, "label": "key_e_up" },
		{ "t": 0.88, "kind": "key", "code": KEY_R, "pressed": true, "label": "key_r_down" },
		{ "t": 0.98, "kind": "key", "code": KEY_R, "pressed": false, "label": "key_r_up" },
		{ "t": 1.00, "kind": "key", "code": KEY_F, "pressed": true, "label": "key_f_down" },
		{ "t": 1.10, "kind": "key", "code": KEY_F, "pressed": false, "label": "key_f_up" },
		{ "t": 1.12, "kind": "mouse_button", "code": MOUSE_BUTTON_RIGHT, "pressed": true, "label": "rmb_down" },
		{ "t": 1.15, "kind": "mouse_motion", "rel": Vector2(120.0, 0.0), "label": "drag_orbit_xy" },
		{ "t": 1.18, "kind": "mouse_motion", "rel": Vector2(0.0, 60.0), "label": "drag_orbit_pitch" },
		{ "t": 1.21, "kind": "mouse_button", "code": MOUSE_BUTTON_RIGHT, "pressed": false, "label": "rmb_up" },
		{ "t": 1.25, "kind": "mouse_button", "code": MOUSE_BUTTON_WHEEL_UP, "pressed": true, "label": "wheel_up" },
		{ "t": 1.28, "kind": "key", "code": KEY_W, "pressed": true, "label": "key_w_down" },
		{ "t": 1.42, "kind": "key", "code": KEY_W, "pressed": false, "label": "key_w_up" },
		{ "t": 1.45, "kind": "key", "code": KEY_HOME, "pressed": true, "label": "key_home_down" },
		{ "t": 1.50, "kind": "key", "code": KEY_HOME, "pressed": false, "label": "key_home_up" },
		{ "t": 1.53, "kind": "key", "code": KEY_G, "pressed": true, "label": "key_g_down" },
		{ "t": 1.58, "kind": "key", "code": KEY_G, "pressed": false, "label": "key_g_up" },
		{ "t": 1.62, "kind": "report", "label": "report" },
	]


## Dispatches one scripted input-self-test action through Input.parse_input_event and flushes events.
func _selftest_dispatch(p_action: Dictionary) -> void:
	var kind := str(p_action["kind"])
	if kind == "key":
		var ev := InputEventKey.new()
		ev.keycode = int(p_action["code"])
		ev.physical_keycode = int(p_action["code"])
		ev.pressed = bool(p_action["pressed"])
		Input.parse_input_event(ev)
	elif kind == "mouse_button":
		var mb := InputEventMouseButton.new()
		mb.button_index = int(p_action["code"])
		mb.pressed = bool(p_action["pressed"])
		mb.position = Vector2(640.0, 360.0)
		Input.parse_input_event(mb)
	elif kind == "mouse_motion":
		var mm := InputEventMouseMotion.new()
		mm.relative = p_action["rel"]
		mm.position = Vector2(640.0, 360.0)
		Input.parse_input_event(mm)
	Input.flush_buffered_events()


## Prints the current camera/sun state for one input-self-test action.
func _selftest_log(p_label: String) -> void:
	var cam_pos := _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	print("ANIM_BENCH_INPUT_SELFTEST action=%s pitch=%.3f azimuth=%.3f orbit=%s cam=(%.3f,%.3f,%.3f) focus=(%.3f,%.3f,%.3f)" % [
		p_label, _sun_elevation, _sun_azimuth, str(_sun_auto_orbit).to_lower(),
		cam_pos.x, cam_pos.y, cam_pos.z, _cam_focus.x, _cam_focus.y, _cam_focus.z,
	])


## Advances the scripted input self-test, dispatching due actions and reporting reset results.
func _run_input_selftest() -> void:
	if not _input_selftest:
		return
	var now_usec := Time.get_ticks_usec()
	if _selftest_start_usec == 0:
		if _flyby_camera == null or _sun_light == null:
			return
		_selftest_start_usec = now_usec
		_selftest_init()
		_selftest_log("start")
	var elapsed := float(now_usec - _selftest_start_usec) / 1000000.0
	while _selftest_step < _selftest_actions.size() and elapsed >= float(_selftest_actions[_selftest_step]["t"]):
		var action: Dictionary = _selftest_actions[_selftest_step]
		_selftest_step += 1
		if str(action["kind"]) == "report":
			_selftest_log("final")
			var cam_pos := _flyby_camera.global_position
			var cam_ok := cam_pos.distance_to(_selftest_home_cam) < 0.001 and _cam_focus.distance_to(_selftest_home_focus) < 0.001
			var sun_ok := absf(_sun_elevation - _selftest_home_sun.x) < 0.001 and absf(_sun_azimuth - _selftest_home_sun.y) < 0.001 and not _sun_auto_orbit
			print("ANIM_BENCH_INPUT_SELFTEST_DONE camera_reset_ok=%s sun_reset_ok=%s" % [str(cam_ok).to_lower(), str(sun_ok).to_lower()])
			_input_selftest = false
		else:
			_selftest_dispatch(action)
			if str(action["label"]) in ["key_L_up", "key_L_up2", "key_right_up", "key_up_up", "key_q_up", "key_e_up", "key_r_up", "key_f_up", "drag_orbit_xy", "drag_orbit_pitch", "wheel_up", "key_w_up", "key_home_up", "key_g_up"]:
				_selftest_log(str(action["label"]))


## Applies scripted sun motion and held-key camera/sun motion for one frame.
func _update_interactive(p_dt: float) -> void:
	# Applies scripted sun motion and held-key camera/sun motion each frame.
	if _sun_light == null:
		return
	_update_sun_motion(p_dt)
	if _flyby or _flyby_camera == null:
		return
	_update_camera_auto_orbit(p_dt)
	_update_camera_key_orbit(p_dt)
	_update_camera_key_move(p_dt)


## Advances scripted sun orbit/tilt and held-key sun changes, then updates the sun light rotation.
func _update_sun_motion(p_dt: float) -> void:
	var sun_changed := _sun_auto_orbit or _sun_tilt_speed != 0.0 or _sun_key_left or _sun_key_right or _sun_key_up or _sun_key_down
	if _sun_auto_orbit:
		_sun_azimuth += _sun_auto_orbit_speed * p_dt
	if _sun_tilt_speed != 0.0:
		_sun_elevation += _sun_tilt_speed * p_dt
		if _sun_elevation <= SUN_PITCH_HIGH:
			_sun_elevation = SUN_PITCH_HIGH
			_sun_tilt_speed = -_sun_tilt_speed
		elif _sun_elevation >= SUN_PITCH_LOW:
			_sun_elevation = SUN_PITCH_LOW
			_sun_tilt_speed = -_sun_tilt_speed
	var sun_step := 60.0 * p_dt
	if _sun_key_left:
		_sun_azimuth -= sun_step
	if _sun_key_right:
		_sun_azimuth += sun_step
	if _sun_key_up:
		_sun_elevation = clampf(_sun_elevation - sun_step, SUN_PITCH_HIGH, SUN_PITCH_LOW)
	if _sun_key_down:
		_sun_elevation = clampf(_sun_elevation + sun_step, SUN_PITCH_HIGH, SUN_PITCH_LOW)
	if not sun_changed:
		return
	_sun_azimuth = fposmod(_sun_azimuth + 180.0, 360.0) - 180.0
	_sun_light.rotation_degrees = Vector3(_sun_elevation, _sun_azimuth, 0.0)


## Applies the optional scripted camera turntable orbit around the current focus.
func _update_camera_auto_orbit(p_dt: float) -> void:
	if _cam_auto_orbit_speed == 0.0:
		return
	# Scripted turntable around the current focus; reuses the same orbit
	# math as the interactive drag control.
	_cam_orbit(deg_to_rad(_cam_auto_orbit_speed) * p_dt / CAM_LOOK_SENS, 0.0)


## Applies Q/E yaw and R/F elevation key orbits around the camera focus.
func _update_camera_key_orbit(p_dt: float) -> void:
	# Q/E yaw and R/F elevation orbit the camera around the focus.
	if not (_cam_key_yaw_left or _cam_key_yaw_right or _cam_key_elev_up or _cam_key_elev_down):
		return
	var orbit_dx := 0.0
	var orbit_dy := 0.0
	if _cam_key_yaw_left:
		orbit_dx -= deg_to_rad(90.0) * p_dt / CAM_LOOK_SENS
	if _cam_key_yaw_right:
		orbit_dx += deg_to_rad(90.0) * p_dt / CAM_LOOK_SENS
	if _cam_key_elev_up:
		orbit_dy += deg_to_rad(60.0) * p_dt / CAM_LOOK_SENS
	if _cam_key_elev_down:
		orbit_dy -= deg_to_rad(60.0) * p_dt / CAM_LOOK_SENS
	_cam_orbit(orbit_dx, orbit_dy)


## Applies WASD horizontal camera and focus movement in the camera's view plane.
func _update_camera_key_move(p_dt: float) -> void:
	if not (_cam_key_forward or _cam_key_back or _cam_key_left or _cam_key_right):
		return
	var cam := _flyby_camera
	var basis := cam.global_transform.basis
	var fwd := -basis.z
	fwd.y = 0.0
	if fwd.length_squared() < 1e-6:
		fwd = Vector3.FORWARD
	fwd = fwd.normalized()
	var right := basis.x
	right.y = 0.0
	if right.length_squared() < 1e-6:
		right = Vector3.RIGHT
	right = right.normalized()
	var move := Vector3.ZERO
	if _cam_key_forward:
		move += fwd
	if _cam_key_back:
		move -= fwd
	if _cam_key_right:
		move += right
	if _cam_key_left:
		move -= right
	if move.length_squared() <= 0.0:
		return
	var dist := cam.global_position.distance_to(_cam_focus)
	var speed := maxf(1.5, dist * 0.65)
	if _cam_key_fast:
		speed *= 3.0
	var delta := move.normalized() * speed * p_dt
	_cam_focus += delta
	cam.global_position += delta


## Orbits the camera around _cam_focus by drag deltas while keeping it above the ground.
func _cam_orbit(p_dx: float, p_dy: float) -> void:
	# Orbits the camera around _cam_focus (drag right grabs the world right,
	# drag down moves the camera up), keeping it above the ground.
	var cam := _flyby_camera
	if cam == null:
		return
	var offset := cam.global_position - _cam_focus
	var dist := offset.length()
	if dist < 0.001:
		return
	var yaw := Basis(Vector3.UP, -p_dx * CAM_LOOK_SENS)
	var right := (yaw * cam.global_transform.basis.x).normalized()
	var pitch := Basis(right, -p_dy * CAM_LOOK_SENS)
	offset = pitch * (yaw * offset)
	var min_y := CAM_MIN_HEIGHT - _cam_focus.y
	if offset.y < min_y:
		offset.y = min_y
		offset = offset.normalized() * dist
	var max_y := dist * 0.999
	if offset.y > max_y:
		offset.y = max_y
		offset = offset.normalized() * dist
	cam.global_position = _cam_focus + offset
	cam.look_at(_cam_focus, Vector3.UP)


## Slides camera and focus together in the view plane by drag deltas.
func _cam_pan(p_dx: float, p_dy: float) -> void:
	# Slides focus and camera together in the view plane (drag moves the scene
	# with the cursor).
	var cam := _flyby_camera
	if cam == null:
		return
	var dist := cam.global_position.distance_to(_cam_focus)
	var scale := maxf(0.001, dist) * CAM_PAN_SENS
	var basis := cam.global_transform.basis
	var delta := (-basis.x * p_dx + basis.y * p_dy) * scale
	_cam_focus += delta
	cam.global_position += delta


## Dollies the camera toward/away from _cam_focus by p_factor within distance limits.
func _cam_zoom(p_factor: float) -> void:
	# Dollies toward/away from _cam_focus without changing orientation.
	var cam := _flyby_camera
	if cam == null:
		return
	var offset := cam.global_position - _cam_focus
	var dist := offset.length()
	if dist < 0.0001:
		return
	var new_dist := clampf(dist * p_factor, CAM_ORBIT_MIN_DIST, CAM_ORBIT_MAX_DIST)
	cam.global_position = _cam_focus + offset * (new_dist / dist)


## Restores the camera transform and focus to the recorded home state.
func _cam_reset() -> void:
	if _flyby_camera == null:
		return
	_flyby_camera.transform = _cam_home_transform
	_cam_focus = _cam_home_focus


## Restores the sun pitch/azimuth home values and disables automatic orbit/tilt.
func _sun_reset() -> void:
	_sun_elevation = _sun_home_pitch
	_sun_azimuth = _sun_home_azimuth
	_sun_tilt_speed = 0.0
	_sun_auto_orbit = false
	if _sun_light != null:
		_sun_light.rotation_degrees = Vector3(_sun_elevation, _sun_azimuth, 0.0)


## Selects p_clip_name on one AnimationPlayer, loops it and seeks to the deterministic per-avatar phase; returns false when the clip is missing.
func _setup_player_clip(player: AnimationPlayer, p_avatar_index: int, p_clip_name: String) -> bool:
	# Selects one clip on one avatar AnimationPlayer and seeks it to the same
	# deterministic per-avatar initial phase used by the SAT phase model.
	var animation := player.get_animation(p_clip_name)
	if animation == null:
		return false
	animation.loop_mode = Animation.LOOP_LINEAR
	if not _clips_found.has(p_clip_name):
		_clips_found.append(p_clip_name)
	player.play(p_clip_name)
	var length := maxf(animation.length, 0.001)
	var base_phase := 0.0 if not _animate else fposmod(float(p_avatar_index) * 0.137, length)
	var phase := fposmod(base_phase + _anim_phase * length, length)
	player.seek(phase, true)
	player.speed_scale = _anim_speed
	if not _animate:
		player.pause()
	return true


## Walks an avatar for AnimationPlayers, sets up the selected clip and records the avatar's configured players.
func _configure_avatar(avatar: Node3D, index: int) -> void:
	var players: Array[AnimationPlayer] = []
	_collect_nodes(avatar, players)
	var configured: Array = []
	for player in players:
		var clip_name := _pick_clip(player)
		if clip_name.is_empty():
			continue
		if not _setup_player_clip(player, index, clip_name):
			continue
		configured.append(player)
		if _animate:
			_animated_players += 1
	if index >= _avatar_players.size():
		_avatar_players.resize(index + 1)
	_avatar_players[index] = configured


## Restarts every configured avatar AnimationPlayer with the currently selected clip.
func _reconfigure_all_avatar_animations() -> void:
	# Runtime clip switch: restarts every avatar's AnimationPlayer on the clip
	# selected by _clip, preserving deterministic per-avatar phase offsets.
	for i in _avatar_players.size():
		var configured: Array = _avatar_players[i]
		for player_variant in configured:
			var player := player_variant as AnimationPlayer
			if player == null:
				continue
			var clip_name := _pick_clip(player)
			if clip_name.is_empty():
				continue
			_setup_player_clip(player, i, clip_name)


## Chooses the best matching animation clip name for _clip, falling back to the first non-RESET clip.
func _pick_clip(player: AnimationPlayer) -> String:
	var names := player.get_animation_list()
	for requested in [_clip, _clip.capitalize(), _clip.to_lower()]:
		for name in names:
			if name == requested:
				return name
	for name in names:
		if name != "RESET":
			return name
	return ""


## Recursively collects AnimationPlayers and counts skeletons and (skinned) meshes under node.
func _collect_nodes(node: Node, players: Array[AnimationPlayer]) -> void:
	if node is AnimationPlayer:
		players.append(node)
	elif node is Skeleton3D:
		_skeletons += 1
	elif node is MeshInstance3D:
		_meshes += 1
		var mesh_instance := node as MeshInstance3D
		if mesh_instance.skin != null or str(mesh_instance.skeleton) != "":
			_skinned_meshes += 1
	for child in node.get_children():
		_collect_nodes(child, players)


## Prints a setup trace line to stderr when --trace is enabled.
func _trace(message: String) -> void:
	if _trace_setup:
		# stderr is unbuffered, so the last line survives a hang.
		printerr("SETUP_TRACE ", message)


## Returns a readable name for the configured rendering thread model.
func _thread_model_name() -> String:
	var tm := int(ProjectSettings.get_setting("rendering/driver/threads/thread_model", 1))
	match tm:
		1:
			return "Safe"
		2:
			return "Separate"
		_:
			return str(tm)


## Returns the comma-separated list of enabled rendering threading modules, or n/a/none.
func _threading_modules_string() -> String:
	if not RenderingServer.has_method("get_threading_modules"):
		return "n/a"
	var modules: Array[String] = []
	for id in RenderingServer.call("get_threading_modules"):
		if RenderingServer.call("is_threading_module_enabled", id):
			modules.append(str(id))
	return ",".join(modules) if not modules.is_empty() else "none"


## Returns the rendering worker thread count when the API is available.
func _worker_count() -> int:
	if RenderingServer.has_method("get_worker_thread_count"):
		return int(RenderingServer.call("get_worker_thread_count"))
	return 0


## Returns the engine GPI SIMD enabled state as a string, or n/a.
func _gpi_simd_state() -> String:
	if Engine.has_method("is_gpi_simd_enabled"):
		return str(Engine.call("is_gpi_simd_enabled"))
	return "n/a"


## Returns the GDR mode and enabled stage names as a compact string, or n/a.
func _gdr_state_string() -> String:
	if not Engine.has_method("get_gdr_effective_stages"):
		return "n/a"
	var stages: Dictionary = Engine.call("get_gdr_effective_stages")
	var mode := str(stages.get("mode", "n/a"))
	var enabled: Array[String] = []
	for key in ["gpu_culling", "gpu_occlusion", "gpu_lod", "gpu_instance_prep", "gpu_indirect_draw", "gpu_animation", "gpu_skinning", "gpu_spatial_processing", "gpu_command_bins", "gpu_animation_lod", "gpu_render_list"]:
		var info: Variant = stages.get(key, {})
		if info is Dictionary and bool((info as Dictionary).get("enabled", false)):
			enabled.append(key)
	return "%s:%s" % [mode, ",".join(enabled) if not enabled.is_empty() else "none"]


## Returns the engine version string with an abbreviated git hash when present.
func _godot_version_string() -> String:
	var info := Engine.get_version_info()
	var text := str(info.get("string", "unknown"))
	var hash := str(info.get("hash", ""))
	if hash.length() > 9:
		hash = hash.substr(0, 9)
	if not hash.is_empty():
		text += " " + hash
	return text


## Returns physical RAM in use in bytes, or -1 when unavailable.
func _mem_sys_used_bytes() -> int:
	var info := OS.get_memory_info()
	var physical := int(info.get("physical", -1))
	var free := int(info.get("free", -1))
	if physical <= 0 or free < 0:
		return -1
	return physical - free


## Returns engine video memory usage in bytes.
func _mem_vram_used_bytes() -> int:
	return int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED))


## Returns engine texture memory usage in bytes.
func _mem_texture_used_bytes() -> int:
	return int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TEXTURE_MEM_USED))


## Returns engine buffer memory usage in bytes.
func _mem_buffer_used_bytes() -> int:
	return int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_BUFFER_MEM_USED))


## Captures baseline memory counters and initialises peak tracking.
func _mem_capture_start() -> void:
	var sys_used := _mem_sys_used_bytes()
	var vram := _mem_vram_used_bytes()
	var tex := _mem_texture_used_bytes()
	var buf := _mem_buffer_used_bytes()
	var stat := int(Performance.get_monitor(Performance.MEMORY_STATIC))
	_mem_start_sys_ram_used = sys_used
	_mem_peak_sys_ram_used = sys_used
	_mem_start_vram_used = vram
	_mem_peak_vram_used = vram
	_mem_peak_texture_used = tex
	_mem_peak_buffer_used = buf
	_mem_start_static_used = stat
	_mem_peak_static_used = stat
	_mem_last_sample_usec = Time.get_ticks_usec()
	_mem_samples = 1


## Samples memory counters and updates peaks, throttled to 10 Hz unless force is true.
func _mem_sample(force := false) -> void:
	var now := Time.get_ticks_usec()
	if not force and now - _mem_last_sample_usec < 100000:
		return
	_mem_last_sample_usec = now
	var sys_used := _mem_sys_used_bytes()
	if sys_used > _mem_peak_sys_ram_used:
		_mem_peak_sys_ram_used = sys_used
	var vram := _mem_vram_used_bytes()
	if vram > _mem_peak_vram_used:
		_mem_peak_vram_used = vram
	var tex := _mem_texture_used_bytes()
	if tex > _mem_peak_texture_used:
		_mem_peak_texture_used = tex
	var buf := _mem_buffer_used_bytes()
	if buf > _mem_peak_buffer_used:
		_mem_peak_buffer_used = buf
	var stat := int(Performance.get_monitor(Performance.MEMORY_STATIC))
	if stat > _mem_peak_static_used:
		_mem_peak_static_used = stat
	_mem_samples += 1


## Converts a byte count to MiB.
func _mb(bytes: int) -> float:
	return float(bytes) / (1024.0 * 1024.0)


## Returns the RuntimeProfiler enabled state as on/off, or n/a.
func _profiler_state() -> String:
	if not Engine.has_singleton("RuntimeProfiler"):
		return "n/a"
	var profiler = Engine.get_singleton("RuntimeProfiler")
	if profiler == null:
		return "n/a"
	return "on" if bool(profiler.call("is_enabled")) else "off"


## Returns a one-line summary of thread model, workers, modules, atlas, bone-batch and profiler state.
func _threading_summary() -> String:
	return "thread_model=%s workers=%d modules=[%s] atlas=%d bone_batch=%s profiler=%s" % [
		_thread_model_name(),
		_worker_count(),
		_threading_modules_string(),
		int(ProjectSettings.get_setting("rendering/skinning/skeleton_atlas_mode", 2)),
		str(bool(ProjectSettings.get_setting("rendering/skinning/bone_batch_upload", true))),
		_profiler_state(),
	]


## Rebuilds the HUD label text from current benchmark, memory, SAT and sun state.
func _refresh_label() -> void:
	if _label == null:
		return
	var lines := [
		"%d-avatar animation benchmark" % _instances,
		"Godot: %s" % _godot_version_string(),
		"renderer: %s" % RenderingServer.get_current_rendering_driver_name(),
		"method: %s" % RenderingServer.get_current_rendering_method(),
		"adapter: %s" % RenderingServer.get_video_adapter_name(),
		"arm: %s" % (_arm_label if not _arm_label.is_empty() else "(none)"),
		"threads: %s" % _threading_summary(),
		"instances: %d  clip: %s  anim: %s  shadows: %s  profile: %s" % [
			_instances, _clip, str(_animate), str(_shadows), str(_profile_enabled),
		],
		"LIVE FPS: %.2f   frame: %.2f ms   (wall clock, %.1fs window)" % [
			_hud_fps, _hud_frame_ms, LIVE_HUD_WINDOW_SECONDS,
		],
		"frames processed: %d   engine process: %d   drawn: %d" % [
			_hud_total_frames, Engine.get_process_frames(), Engine.get_frames_drawn(),
		],
		"mem: sys_ram_peak %.0f MB (delta %+.0f)  engine_vram_peak %.0f MB (delta %+.0f)" % [
			_mb(_mem_peak_sys_ram_used),
			_mb(_mem_peak_sys_ram_used - _mem_start_sys_ram_used),
			_mb(_mem_peak_vram_used),
			_mb(_mem_peak_vram_used - _mem_start_vram_used),
		],
	]
	if _sat:
		lines.append(_sat_config_summary())
	if not _result_summary.is_empty():
		lines.append(_result_summary)
	lines.append("camera: LMB/RMB orbit  MMB/Shift+RMB pan  wheel zoom  WASD move  Q/E rotate  R/F elevation  Shift fast  Home reset")
	lines.append("sun: pitch %.0f  yaw %.0f  orbit=%s | Left/Right yaw, Up/Down pitch, L orbit, G reset" % [
		_sun_elevation, fposmod(_sun_azimuth + 180.0, 360.0) - 180.0, "on" if _sun_auto_orbit else "off",
	])
	_label.text = "\n".join(lines)


## Scales the fly-by phase durations to the configured sample window, or sets a minimal timeline when fly-by is off.
func _configure_flyby_timing() -> void:
	if not _flyby:
		_flyby_settle_seconds = 0.0
		_flyby_descent_seconds = maxf(0.5, _sample_seconds * 0.5)
		_flyby_closeup_seconds = 0.0
		_flyby_ascent_seconds = 0.0
		_flyby_motion_seconds = _flyby_descent_seconds
		return
	var total := maxf(_sample_seconds, 2.0)
	var settle_fraction := FLYBY_SETTLE_SECONDS / FLYBY_DEFAULT_SAMPLE_SECONDS
	_flyby_settle_seconds = minf(FLYBY_SETTLE_SECONDS, total * settle_fraction)
	var moving_total := maxf(0.75, total - _flyby_settle_seconds)
	var base_moving := FLYBY_DESCENT_SECONDS + FLYBY_CLOSEUP_SECONDS + FLYBY_ASCENT_SECONDS
	var scale := moving_total / base_moving
	_flyby_descent_seconds = maxf(0.25, FLYBY_DESCENT_SECONDS * scale)
	_flyby_closeup_seconds = maxf(0.25, FLYBY_CLOSEUP_SECONDS * scale)
	_flyby_ascent_seconds = maxf(0.25, FLYBY_ASCENT_SECONDS * scale)
	_flyby_motion_seconds = _flyby_descent_seconds + _flyby_closeup_seconds + _flyby_ascent_seconds


## Smoothstep easing over clamped unit progress.
func _flyby_smooth(p_t: float) -> float:
	var t := clampf(p_t, 0.0, 1.0)
	return t * t * (3.0 - 2.0 * t)


## Derivative of the smoothstep easing over clamped unit progress.
func _flyby_smooth_speed(p_t: float) -> float:
	# Derivative of _flyby_smooth over unit progress.
	var t := clampf(p_t, 0.0, 1.0)
	return 6.0 * t * (1.0 - t)


## Returns top/bottom height and radius bounds for the fly-by spiral scaled to the grid.
func _flyby_spiral_dimensions() -> Dictionary:
	var d := maxf(_grid_max_dim, 1.0)
	return {
		"top_height": d * FLYBY_TOP_HEIGHT_FACTOR + FLYBY_TOP_HEIGHT_MARGIN,
		"top_radius": d * FLYBY_TOP_RADIUS_FACTOR,
		"bottom_height": clampf(d * 0.04, FLYBY_BOTTOM_HEIGHT_MIN, FLYBY_BOTTOM_HEIGHT_MAX),
		"bottom_radius": clampf(d * 0.07, FLYBY_BOTTOM_RADIUS_MIN, FLYBY_BOTTOM_RADIUS_MAX),
	}


## Resets fly-by per-phase frame/sample tracking and trace records.
func _flyby_reset_tracking() -> void:
	_flyby_phase_frames = {
		"top_settle": [],
		"spiral_down": [],
		"closeup_hold": [],
		"spiral_up": [],
	}
	_flyby_phase_samples = {
		"top_settle": [],
		"spiral_down": [],
		"closeup_hold": [],
		"spiral_up": [],
	}
	_flyby_last_sampled_phase = ""
	_flyby_trace_records.clear()


## Appends one engine LOD stats sample for the current fly-by phase.
func _record_flyby_phase_sample(p_elapsed: float, p_stats: Dictionary) -> void:
	if not _flyby_phase_samples.has(_flyby_phase):
		return
	var list: Array = _flyby_phase_samples[_flyby_phase]
	list.append({
		"t": p_elapsed,
		"anim_cost_last_ms": float(p_stats.get("animation_cost_last_ms", 0.0)),
		"anim_cost_avg_ms": float(p_stats.get("animation_cost_avg_ms", 0.0)),
		"m4_tasks_last": int(p_stats.get("m4_skinning_tasks_last", 0)),
		"m4_dispatches_last": int(p_stats.get("m4_skinning_dispatches_last", 0)),
		"bucket_count": int(p_stats.get("bucket_count", 0)),
		"transitions_up": int(p_stats.get("controller_transitions_up", 0)),
		"transitions_down": int(p_stats.get("controller_transitions_down", 0)),
		"eval_this_frame": int(p_stats.get("evaluated_this_frame", 0)),
		"skip_this_frame": int(p_stats.get("skipped_this_frame", 0)),
		"lod_vis_0": int(p_stats.get("mesh_lod_vis_0", 0)),
		"lod_vis_1": int(p_stats.get("mesh_lod_vis_1", 0)),
		"lod_vis_2": int(p_stats.get("mesh_lod_vis_2", 0)),
		"lod_vis_3": int(p_stats.get("mesh_lod_vis_3", 0)),
		"lod_offscreen": int(p_stats.get("mesh_lod_offscreen", 0)),
	})


## Evaluates the timed fly-by spiral and positions the camera for the given sample elapsed time.
func _update_flyby_camera(p_elapsed: float) -> void:
	if not _flyby or _flyby_camera == null:
		return
	var settle_seconds := maxf(0.0, _flyby_settle_seconds)
	var descent_seconds := maxf(0.001, _flyby_descent_seconds)
	var closeup_seconds := maxf(0.001, _flyby_closeup_seconds)
	var ascent_seconds := maxf(0.001, _flyby_ascent_seconds)
	var t := clampf(p_elapsed, 0.0, maxf(0.001, _sample_seconds))
	_advance_flyby_phase(t, settle_seconds, descent_seconds, closeup_seconds, ascent_seconds)
	var dims := _flyby_spiral_dimensions()
	var top_h: float = float(dims["top_height"])
	var top_r: float = float(dims["top_radius"])
	var bottom_h: float = float(dims["bottom_height"])
	var bottom_r: float = float(dims["bottom_radius"])
	var height_s := _flyby_spiral_s
	var angle := _flyby_azimuth
	var height := lerpf(top_h, bottom_h, height_s)
	var radius := lerpf(top_r, bottom_r, height_s)
	var pos := _flyby_center + Vector3(sin(angle) * radius, height, cos(angle) * radius)
	if _terrain_enabled:
		pos.y = maxf(pos.y, _terrain_height_at(pos.x, pos.z) + 1.5)
	_flyby_camera.look_at_from_position(pos, _flyby_center, Vector3.UP)
	_flyby_progress = clampf(t / maxf(0.001, _sample_seconds), 0.0, 1.0)
	_flyby_zoom = height / maxf(0.001, top_h)
	_flyby_radius = radius
	_flyby_height = height


## Computes the fly-by phase, spiral progress, azimuth and angular speed for elapsed time and writes them to the fly-by state.
func _advance_flyby_phase(p_t: float, p_settle_seconds: float, p_descent_seconds: float, p_closeup_seconds: float, p_ascent_seconds: float) -> void:
	var descent_angle := TAU * FLYBY_DESCENT_TURNS
	var closeup_angle := TAU * FLYBY_CLOSEUP_TURNS
	var ascent_angle := TAU * FLYBY_ASCENT_TURNS
	if p_t < p_settle_seconds:
		_flyby_phase = "top_settle"
		_flyby_spiral_s = 0.0
		_flyby_azimuth = 0.0
		_flyby_angular_speed = 0.0
		return
	if p_t < p_settle_seconds + p_descent_seconds:
		_flyby_phase = "spiral_down"
		var u := (p_t - p_settle_seconds) / p_descent_seconds
		var height_s := _flyby_smooth(u)
		_flyby_spiral_s = height_s
		_flyby_azimuth = descent_angle * height_s
		_flyby_angular_speed = descent_angle * _flyby_smooth_speed(u) / p_descent_seconds
		return
	if p_t < p_settle_seconds + p_descent_seconds + p_closeup_seconds:
		_flyby_phase = "closeup_hold"
		var u := (p_t - p_settle_seconds - p_descent_seconds) / p_closeup_seconds
		_flyby_spiral_s = 1.0
		_flyby_azimuth = descent_angle + closeup_angle * _flyby_smooth(u)
		_flyby_angular_speed = closeup_angle * _flyby_smooth_speed(u) / p_closeup_seconds
		return
	_flyby_phase = "spiral_up"
	var u := clampf((p_t - p_settle_seconds - p_descent_seconds - p_closeup_seconds) / p_ascent_seconds, 0.0, 1.0)
	# Accelerate out of the close-up: slow at first, then a fast zoom-out.
	_flyby_spiral_s = 1.0 - u * u
	_flyby_azimuth = descent_angle + closeup_angle + ascent_angle * u * u
	_flyby_angular_speed = ascent_angle * 2.0 * u / p_ascent_seconds


## Emits the throttled fly-by JSON timeline line, or samples quiet-mode stats only.
func _emit_flyby_timeline(p_elapsed: float, p_force_end := false) -> void:
	if not _flyby:
		return
	var due := p_elapsed >= _flyby_next_log_time
	if not _flyby_timeline_enabled and _flyby_phase != _flyby_last_sampled_phase:
		due = true
	if not p_force_end and not due:
		return
	if not p_force_end:
		var sample_interval := FLYBY_TIMELINE_INTERVAL if _flyby_timeline_enabled else FLYBY_QUIET_SAMPLE_INTERVAL
		while _flyby_next_log_time <= p_elapsed:
			_flyby_next_log_time += sample_interval
	var stats: Dictionary = {}
	if Engine.has_method("get_gdr_animation_lod_stats"):
		stats = Engine.call("get_gdr_animation_lod_stats")
		_record_flyby_phase_sample(p_elapsed, stats)
	_flyby_last_sampled_phase = _flyby_phase
	if not _flyby_timeline_enabled:
		# Quiet mode samples compact engine stats at a low rate (plus phase
		# changes) but skips the large per-0.25s JSON payload/print overhead.
		return
	var cam_pos := Vector3.ZERO
	if _flyby_camera != null:
		cam_pos = _flyby_camera.global_transform.origin
	var payload := {
		"t": p_elapsed,
		"progress": _flyby_progress,
		"phase": _flyby_phase,
		"zoom": _flyby_zoom,
		"azimuth": _flyby_azimuth,
		"radius": _flyby_radius,
		"height": _flyby_height,
		"spiral_s": _flyby_spiral_s,
		"angular_speed_deg_s": rad_to_deg(_flyby_angular_speed),
		"camera": [cam_pos.x, cam_pos.y, cam_pos.z],
		"draws": int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)),
		"primitives": int(RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME)),
		"stats": stats,
	}
	if p_force_end:
		payload["end"] = true
	print("ANIM_BENCH_FLYBY_LINE %s" % JSON.stringify(payload))


## Appends one per-frame JSONL trace record when a fly-by frame trace path is configured.
func _record_flyby_trace_frame(p_elapsed: float, p_frame_dt: float) -> void:
	if _flyby_frame_trace_path.is_empty():
		return
	var stats: Dictionary = {}
	if Engine.has_method("get_gdr_animation_lod_stats"):
		stats = Engine.call("get_gdr_animation_lod_stats")
	_flyby_trace_records.append({
		"t": p_elapsed,
		"phase": _flyby_phase,
		"frame_ms": p_frame_dt * 1000.0,
		"bucket_count": int(stats.get("bucket_count", 0)),
		"bucket_request": str(stats.get("bucket_request", "")),
		"controller_state": str(stats.get("controller_state", "")),
		"evaluated_this_frame": int(stats.get("evaluated_this_frame", 0)),
		"skipped_this_frame": int(stats.get("skipped_this_frame", 0)),
		"forced_this_frame": int(stats.get("forced_this_frame", 0)),
		"animation_cost_last_ms": float(stats.get("animation_cost_last_ms", 0.0)),
		"m4_skinning_tasks_last": int(stats.get("m4_skinning_tasks_last", 0)),
		"gpu_anim_ready_false": int(stats.get("gpu_anim_ready_false", 0)),
		"sat_rebuilds": _sat_rebuild_count,
		"sat_scans": _sat_scan_count,
		"sat_update_ms": _sat_last_update_ms,
		"sat_rebuild_ms": _sat_last_rebuild_ms,
		"sat_scan_ms": _sat_last_scan_ms,
		"sat_resolve_ms": _sat_last_resolve_ms,
		"sat_assign_ms": _sat_last_assign_ms,
		"sat_surface_ms": _sat_last_surface_ms,
		"sat_toggle_ms": _sat_last_toggle_ms,
		"sat_changed_slots": _sat_changed_slots,
		"sat_upload_regions": _sat_upload_regions,
		"sat_atlas_mb": float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0),
		"sat_hybrid": 1 if _sat_has_mixed_native_atlas() else 0,
		"sat_tier_count": _sat_tier_count,
		"sat_real": _sat_real_count,
		"sat_toggles": _sat_shadow_toggle_count,
	})


## Writes accumulated fly-by trace records to the configured JSONL file.
func _write_flyby_trace() -> void:
	if _flyby_frame_trace_path.is_empty():
		return
	var dir := _flyby_frame_trace_path.get_base_dir()
	if not dir.is_empty():
		DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(dir))
	var file := FileAccess.open(_flyby_frame_trace_path, FileAccess.WRITE)
	if file == null:
		push_error("Failed to open flyby trace path: %s" % _flyby_frame_trace_path)
		return
	for entry in _flyby_trace_records:
		file.store_line(JSON.stringify(entry))
	file.close()
	print("ANIM_BENCH_FLYBY_TRACE path=%s frames=%d" % [_flyby_frame_trace_path, _flyby_trace_records.size()])


## Saves the current viewport image as the next fly-by PNG sequence frame when recording is enabled.
func _flyby_record_frame() -> void:
	if _flyby_record_dir.is_empty():
		return
	var image := get_viewport().get_texture().get_image()
	if image == null:
		return
	var path := "%s/frame_%04d.png" % [_flyby_record_dir, _flyby_record_frames]
	var err := image.save_png(path)
	if err == OK:
		_flyby_record_frames += 1
	else:
		push_error("Failed to save flyby record frame: %s err=%d" % [path, err])


## Main frame loop: updates timing, input, SAT and animations, runs warmup/sample windows and reports when done.
func _process(_delta: float) -> void:
	_maybe_switch_gdr_budget()
	# Use wall-clock time, not engine delta: at very low FPS the engine's
	# process delta is clamped/smoothed and does not match real elapsed time.
	# Warmup also waits for a minimum frame count so a long first-frame
	# pipeline-compilation stall cannot consume the sample window.
	var now_usec := Time.get_ticks_usec()
	var frame_dt := _advance_frame_clock(now_usec)
	_mem_sample()
	_run_input_selftest()
	_update_interactive(frame_dt)
	if not _reported:
		_update_moving_crowd(frame_dt)
	_update_sat_timing(frame_dt)
	_run_anim_change_test(now_usec)
	_maybe_switch_clip_from_option(now_usec)
	_refresh_live_hud(now_usec)
	if _reported:
		return
	if not _sampling:
		_update_warmup(now_usec, frame_dt)
		return
	_update_sampling(now_usec, frame_dt)


## Applies the optional mid-sample GDR animation LOD budget switch when its scheduled sample frame is reached.
func _maybe_switch_gdr_budget() -> void:
	if _gdr_budget_switched or not _sampling or _gdr_budget_switch_at_frame <= 0 or _gdr_budget_switch_ms <= 0.0:
		return
	var sample_frame := int(Engine.get_process_frames()) - _sample_start_process_frames
	if sample_frame < _gdr_budget_switch_at_frame:
		return
	_gdr_budget_switched = true
	if not Engine.has_method("set_gdr_animation_lod_budget_ms"):
		return
	Engine.call("set_gdr_animation_lod_budget_ms", _gdr_budget_switch_ms)
	print("ANIM_BENCH_ANIM_LOD_BUDGET_SWITCH sample_frame=%d budget_ms=%.3f" % [sample_frame, _gdr_budget_switch_ms])


## Initialises first-frame timestamps, updates frame counters and returns the wall-clock frame delta.
func _advance_frame_clock(p_now_usec: int) -> float:
	if _first_process_usec == 0:
		_first_process_usec = p_now_usec
		_last_frame_usec = p_now_usec
		_hud_window_start_usec = p_now_usec
	var frame_dt := float(p_now_usec - _last_frame_usec) / 1000000.0
	_last_frame_usec = p_now_usec
	_process_frames += 1
	_hud_total_frames += 1
	_hud_window_frames += 1
	return frame_dt


## Runs the SAT update for one frame and records its elapsed time.
func _update_sat_timing(p_frame_dt: float) -> void:
	var sat_update_t0 := Time.get_ticks_usec()
	_sat_update(p_frame_dt)
	_sat_last_update_ms = float(Time.get_ticks_usec() - sat_update_t0) / 1000.0


## Switches all avatars to the clip_change_test clip once the sample-relative change time is reached.
func _maybe_switch_clip_from_option(p_now_usec: int) -> void:
	if _clip_change_target == "" or not _sampling or _reported or _clip_change_done:
		return
	var elapsed_clip := float(p_now_usec - _sample_start_usec) / 1000000.0
	if elapsed_clip < _clip_change_time:
		return
	_clip_change_done = true
	_sat_switch_clip(_clip_change_target)


## Recomputes live HUD FPS/frame time at the end of each HUD window and refreshes the label.
func _refresh_live_hud(p_now_usec: int) -> void:
	var hud_elapsed := float(p_now_usec - _hud_window_start_usec) / 1000000.0
	if hud_elapsed < LIVE_HUD_WINDOW_SECONDS:
		return
	_hud_fps = float(_hud_window_frames) / maxf(0.001, hud_elapsed)
	_hud_frame_ms = (hud_elapsed / maxf(1.0, float(_hud_window_frames))) * 1000.0
	_hud_window_start_usec = p_now_usec
	_hud_window_frames = 0
	_refresh_label()


## Tracks warmup frame stability and starts the sample window once warmup requirements are met.
func _update_warmup(p_now_usec: int, p_frame_dt: float) -> void:
	var since_first := float(p_now_usec - _first_process_usec) / 1000000.0
	_warmup_frame_times.append(p_frame_dt)
	if _warmup_frame_times.size() > WARMUP_HISTORY_SIZE:
		_warmup_frame_times.pop_front()
	if _is_warmup_frame_stable(p_frame_dt):
		_warmup_stable_frames += 1
	else:
		_warmup_stable_frames = 0
	_warmup_frames_used = _process_frames
	_warmup_seconds_used = since_first
	if _process_frames < MIN_WARMUP_FRAMES or since_first < WARMUP_SECONDS or _warmup_stable_frames < WARMUP_STABLE_FRAMES:
		return
	_begin_sample_window()


## Returns true when the frame time is within tolerance of the recent warmup median.
func _is_warmup_frame_stable(p_frame_dt: float) -> bool:
	if _warmup_frame_times.size() < 3:
		return false
	var warm_sorted := _warmup_frame_times.duplicate()
	warm_sorted.sort()
	var warm_median: float = warm_sorted[warm_sorted.size() / 2]
	if warm_median <= 0.0:
		return false
	return absf(p_frame_dt - warm_median) / warm_median <= WARMUP_STABLE_TOLERANCE


## Marks the start of the measured sample window, resets per-sample engine stats and emits sample-start lines.
func _begin_sample_window() -> void:
	print("ANIM_BENCH_PROFILE_READY warmup_frames=%d warmup_s=%.3f" % [_warmup_frames_used, _warmup_seconds_used])
	if _trace_wait > 0.0:
		OS.delay_msec(int(_trace_wait * 1000.0))
	var sample_start := Time.get_ticks_usec()
	_last_frame_usec = sample_start
	_hud_window_start_usec = sample_start
	_sampling = true
	_sample_start_usec = sample_start
	_sample_start_process_frames = int(Engine.get_process_frames())
	_sample_start_drawn_frames = int(Engine.get_frames_drawn())
	if Engine.has_method("reset_gdr_animation_lod_stats"):
		Engine.call("reset_gdr_animation_lod_stats")
	if _flyby:
		_start_flyby_sampling(sample_start)
	print("ANIM_BENCH_SAMPLE_START usec=%d" % sample_start)


## Resets fly-by tracking/recording at sample start, positions the camera at t=0 and prints fly-by start lines.
func _start_flyby_sampling(p_sample_start: int) -> void:
	_flyby_next_log_time = 0.0
	_flyby_reset_tracking()
	if not _flyby_record_dir.is_empty():
		DirAccess.make_dir_recursive_absolute(_flyby_record_dir)
		_flyby_record_frames = 0
		_flyby_record_start_usec = p_sample_start
	_update_flyby_camera(0.0)
	print("ANIM_BENCH_FLYBY_START sample_seconds=%.3f settle_seconds=%.3f descent_seconds=%.3f closeup_seconds=%.3f ascent_seconds=%.3f motion_seconds=%.3f descent_turns=%.2f closeup_turns=%.2f ascent_turns=%.2f timeline_interval=%.3f record=%s" % [_sample_seconds, _flyby_settle_seconds, _flyby_descent_seconds, _flyby_closeup_seconds, _flyby_ascent_seconds, _flyby_motion_seconds, FLYBY_DESCENT_TURNS, FLYBY_CLOSEUP_TURNS, FLYBY_ASCENT_TURNS, FLYBY_TIMELINE_INTERVAL, _flyby_record_dir])
	print("ANIM_BENCH_FLYBY_LOGGING timeline=%s stats_interval=%.3f trace=%s" % [str(_flyby_timeline_enabled).to_lower(), FLYBY_TIMELINE_INTERVAL if _flyby_timeline_enabled else FLYBY_QUIET_SAMPLE_INTERVAL, _flyby_frame_trace_path])


## Processes one frame inside the sample window: fly-by capture, frame-time recording and end-of-sample report.
func _update_sampling(p_now_usec: int, p_frame_dt: float) -> void:
	_sample_end_usec = p_now_usec
	var sample_elapsed := float(p_now_usec - _sample_start_usec) / 1000000.0
	if _flyby:
		_update_flyby_sample_frame(sample_elapsed, p_frame_dt)
	_perf_frames.append(p_frame_dt)
	_process_times_ms.append(Performance.get_monitor(Performance.TIME_PROCESS) * 1000.0)
	_finish_sample_if_due(p_now_usec, sample_elapsed)


## Records the previous frame, advances the fly-by camera and logs fly-by frame/timeline data.
func _update_flyby_sample_frame(p_sample_elapsed: float, p_frame_dt: float) -> void:
	# Capture the previously rendered frame before moving the camera for this
	# frame so the recorded view reflects the camera actually used.
	if not _flyby_record_dir.is_empty():
		_flyby_record_frame()
	_update_flyby_camera(p_sample_elapsed)
	if _flyby_phase_frames.has(_flyby_phase):
		_flyby_phase_frames[_flyby_phase].append(p_frame_dt)
	_record_flyby_trace_frame(p_sample_elapsed, p_frame_dt)
	_emit_flyby_timeline(p_sample_elapsed)


## Marks the sample complete and emits the end-of-sample report once the duration and frame minimum are met.
func _finish_sample_if_due(p_now_usec: int, p_sample_elapsed: float) -> void:
	if p_sample_elapsed < _sample_seconds or _perf_frames.size() < MIN_SAMPLE_FRAMES:
		return
	_reported = true
	if _flyby:
		_finish_flyby_sampling(p_now_usec, p_sample_elapsed)
	print("ANIM_BENCH_SAMPLE_END usec=%d" % p_now_usec)
	_report()


## Finalises the fly-by camera/timeline, records the last frame and prints the fly-by recording summary.
func _finish_flyby_sampling(p_now_usec: int, p_sample_elapsed: float) -> void:
	_update_flyby_camera(p_sample_elapsed)
	_emit_flyby_timeline(p_sample_elapsed, true)
	if _flyby_record_dir.is_empty():
		return
	_flyby_record_frame()
	var record_elapsed := float(p_now_usec - _flyby_record_start_usec) / 1000000.0
	print("ANIM_BENCH_FLYBY_RECORD path=%s frames=%d elapsed_s=%.3f fps=%.3f" % [
		_flyby_record_dir, _flyby_record_frames, record_elapsed,
		float(_flyby_record_frames) / maxf(0.001, record_elapsed),
	])


## Returns count/last/avg/min/max/median statistics for one numeric key across sample dictionaries.
func _summarize_numeric_samples(p_samples: Array, p_key: String) -> Dictionary:
	var values: Array[float] = []
	for entry in p_samples:
		if entry is Dictionary and (entry as Dictionary).has(p_key):
			values.append(float((entry as Dictionary)[p_key]))
	if values.is_empty():
		return { "count": 0 }
	var total := 0.0
	for v in values:
		total += v
	var sorted_values := values.duplicate()
	sorted_values.sort()
	var n := sorted_values.size()
	var median: float = float(sorted_values[n / 2]) if n % 2 == 1 else (float(sorted_values[n / 2 - 1]) + float(sorted_values[n / 2])) * 0.5
	return {
		"count": n,
		"last": values[-1],
		"avg": total / float(n),
		"min": float(sorted_values[0]),
		"max": float(sorted_values[-1]),
		"median": median,
	}


## Summarizes every tracked fly-by animation metric across phase samples.
func _summarize_phase_samples(p_samples: Array) -> Dictionary:
	return {
		"animation_cost_last_ms": _summarize_numeric_samples(p_samples, "anim_cost_last_ms"),
		"animation_cost_avg_ms": _summarize_numeric_samples(p_samples, "anim_cost_avg_ms"),
		"m4_tasks_last": _summarize_numeric_samples(p_samples, "m4_tasks_last"),
		"m4_dispatches_last": _summarize_numeric_samples(p_samples, "m4_dispatches_last"),
		"bucket_count": _summarize_numeric_samples(p_samples, "bucket_count"),
		"transitions_up": _summarize_numeric_samples(p_samples, "transitions_up"),
		"transitions_down": _summarize_numeric_samples(p_samples, "transitions_down"),
		"evaluated_this_frame": _summarize_numeric_samples(p_samples, "eval_this_frame"),
		"skipped_this_frame": _summarize_numeric_samples(p_samples, "skip_this_frame"),
		"mesh_lod_vis_0": _summarize_numeric_samples(p_samples, "lod_vis_0"),
		"mesh_lod_vis_1": _summarize_numeric_samples(p_samples, "lod_vis_1"),
		"mesh_lod_vis_2": _summarize_numeric_samples(p_samples, "lod_vis_2"),
		"mesh_lod_vis_3": _summarize_numeric_samples(p_samples, "lod_vis_3"),
		"mesh_lod_offscreen": _summarize_numeric_samples(p_samples, "lod_offscreen"),
	}


## Computes frame-time/FPS distribution and spike statistics from frame durations in seconds.
func _summarize_frame_times(p_frames: Array) -> Dictionary:
	var n := p_frames.size()
	if n == 0:
		return { "frames": 0 }
	var sorted_frames := p_frames.duplicate()
	sorted_frames.sort()
	var total := 0.0
	for v in p_frames:
		total += float(v)
	var avg_s := total / float(n)
	var min_s := float(sorted_frames[0])
	var max_s := float(sorted_frames[n - 1])
	var median_s: float = float(sorted_frames[n / 2]) if n % 2 == 1 else (float(sorted_frames[n / 2 - 1]) + float(sorted_frames[n / 2])) * 0.5
	var p95_index := clampi(int(ceil(float(n) * 0.95)) - 1, 0, n - 1)
	var p99_index := clampi(int(ceil(float(n) * 0.99)) - 1, 0, n - 1)
	var p999_index := clampi(int(ceil(float(n) * 0.999)) - 1, 0, n - 1)
	var p95_s := float(sorted_frames[p95_index])
	var p99_s := float(sorted_frames[p99_index])
	var p999_s := float(sorted_frames[p999_index])
	var variance := 0.0
	for v in p_frames:
		var d := float(v) - avg_s
		variance += d * d
	var stddev_s := sqrt(variance / float(n))
	var count_1pct := maxi(1, int(ceil(float(n) * 0.01)))
	var count_01pct := maxi(1, int(ceil(float(n) * 0.001)))
	var tail_1pct := 0.0
	for i in range(n - count_1pct, n):
		tail_1pct += float(sorted_frames[i])
	var tail_01pct := 0.0
	for i in range(n - count_01pct, n):
		tail_01pct += float(sorted_frames[i])
	var low_1pct_ms := (tail_1pct / float(count_1pct)) * 1000.0
	var low_01pct_ms := (tail_01pct / float(count_01pct)) * 1000.0
	var median_ms := median_s * 1000.0
	var spikes_15 := 0
	var spikes_20 := 0
	var over_16_7 := 0
	var over_33_3 := 0
	var over_50 := 0
	for v in p_frames:
		var ms := float(v) * 1000.0
		if ms > median_ms * 1.5:
			spikes_15 += 1
		if ms > median_ms * 2.0:
			spikes_20 += 1
		if ms > 16.7:
			over_16_7 += 1
		if ms > 33.3:
			over_33_3 += 1
		if ms > 50.0:
			over_50 += 1
	return {
		"frames": n,
		"avg_frame_ms": avg_s * 1000.0,
		"median_frame_ms": median_ms,
		"min_frame_ms": min_s * 1000.0,
		"max_frame_ms": max_s * 1000.0,
		"p95_frame_ms": p95_s * 1000.0,
		"p99_frame_ms": p99_s * 1000.0,
		"p999_frame_ms": p999_s * 1000.0,
		"stddev_frame_ms": stddev_s * 1000.0,
		"frame_time_cv_pct": (stddev_s / maxf(avg_s, 0.000001)) * 100.0,
		"avg_fps": 1.0 / maxf(avg_s, 0.000001),
		"fastest_fps": 1.0 / maxf(min_s, 0.000001),
		"slowest_fps": 1.0 / maxf(max_s, 0.000001),
		"low_1pct_frame_ms": low_1pct_ms,
		"low_1pct_fps": 1000.0 / maxf(low_1pct_ms, 0.000001),
		"low_0_1pct_frame_ms": low_01pct_ms,
		"low_0_1pct_fps": 1000.0 / maxf(low_01pct_ms, 0.000001),
		"spikes_over_1_5x_median": spikes_15,
		"spikes_over_2x_median": spikes_20,
		"frames_over_16_7ms": over_16_7,
		"frames_over_33_3ms": over_33_3,
		"frames_over_50ms": over_50,
		"max_over_median": max_s / maxf(median_s, 0.000001),
	}


## Emits the end-of-sample memory, result, sun, shot, fly-by stability and animation-LOD reports and optionally quits.
func _report() -> void:
	var metrics := _compute_report_metrics()
	_emit_gpu_txn()
	_emit_profile()
	_mem_sample(true)
	var mem_deltas := _compute_memory_deltas()
	var gpi := _collect_gpi_report_stats()
	var avg_fps: float = float(metrics["avg_fps"])
	var avg_frame_ms: float = float(metrics["avg_frame_ms"])
	var wall_seconds: float = float(metrics["wall_seconds"])
	var frames: int = int(metrics["frames"])
	var process_frames_delta: int = int(metrics["process_frames_delta"])
	var drawn_frames_delta: int = int(metrics["drawn_frames_delta"])
	var counter_ok: bool = bool(metrics["counter_ok"])
	_result_summary = "verified sample: %.2f FPS / %.2f ms over %.3f s | frames=%d process_delta=%d drawn_delta=%d counter_ok=%s" % [
		avg_fps, avg_frame_ms, wall_seconds, frames, process_frames_delta, drawn_frames_delta, str(counter_ok).to_lower(),
	]
	_refresh_label()
	_print_mem_report(mem_deltas)
	_print_result_report(metrics, gpi, mem_deltas)
	_print_sun_report()
	_save_shot_report()
	if _flyby:
		_report_flyby_stability()
	_report_anim_lod_final()
	if _flyby:
		_write_flyby_trace()
	if _auto_quit:
		get_tree().quit()


## Computes all frame-time, FPS, counter and process-time metrics used by the result report.
func _compute_report_metrics() -> Dictionary:
	var sorted_frames := _perf_frames.duplicate()
	sorted_frames.sort()
	var frame_summary := _summarize_frame_times(_perf_frames)
	var total := 0.0
	for frame_time in _perf_frames:
		total += frame_time
	var frames := _perf_frames.size()
	var wall_seconds := float(_sample_end_usec - _sample_start_usec) / 1000000.0
	var avg_frame_ms := (wall_seconds / maxf(1.0, float(frames))) * 1000.0
	var p95_index := clampi(int(ceil(sorted_frames.size() * 0.95)) - 1, 0, maxi(0, sorted_frames.size() - 1))
	var p95_frame_ms: float = float(sorted_frames[p95_index] if not sorted_frames.is_empty() else 0.0) * 1000.0
	var max_frame_ms: float = float(sorted_frames[-1] if not sorted_frames.is_empty() else 0.0) * 1000.0
	var median_frame_ms: float = float(frame_summary.get("median_frame_ms", 0.0))
	var min_frame_ms: float = float(frame_summary.get("min_frame_ms", 0.0))
	var p99_frame_ms: float = float(frame_summary.get("p99_frame_ms", 0.0))
	var p999_frame_ms: float = float(frame_summary.get("p999_frame_ms", 0.0))
	var over_16_7ms: int = int(frame_summary.get("frames_over_16_7ms", 0))
	var over_33_3ms: int = int(frame_summary.get("frames_over_33_3ms", 0))
	var over_50ms: int = int(frame_summary.get("frames_over_50ms", 0))
	var fastest_fps: float = float(frame_summary.get("fastest_fps", 0.0))
	var slowest_fps: float = float(frame_summary.get("slowest_fps", 0.0))
	var low_1pct_fps: float = float(frame_summary.get("low_1pct_fps", 0.0))
	var low_0_1pct_fps: float = float(frame_summary.get("low_0_1pct_fps", 0.0))
	var stddev_frame_ms: float = float(frame_summary.get("stddev_frame_ms", 0.0))
	var interval_fps := float(frames) / maxf(0.001, total)
	var wall_fps := float(frames) / maxf(0.001, wall_seconds)
	var avg_fps := wall_fps
	var process_frames_delta := int(Engine.get_process_frames()) - _sample_start_process_frames
	var drawn_frames_delta := int(Engine.get_frames_drawn()) - _sample_start_drawn_frames
	var counter_ok := process_frames_delta == frames and drawn_frames_delta == frames
	var process_sorted := _process_times_ms.duplicate()
	process_sorted.sort()
	var process_total := 0.0
	for value in _process_times_ms:
		process_total += value
	var process_avg_ms := process_total / maxf(1.0, float(_process_times_ms.size()))
	var process_p95_index := clampi(int(ceil(process_sorted.size() * 0.95)) - 1, 0, maxi(0, process_sorted.size() - 1))
	var process_p95_ms: float = float(process_sorted[process_p95_index] if not process_sorted.is_empty() else 0.0)
	return {
		"frames": frames,
		"wall_seconds": wall_seconds,
		"avg_frame_ms": avg_frame_ms,
		"p95_frame_ms": p95_frame_ms,
		"max_frame_ms": max_frame_ms,
		"median_frame_ms": median_frame_ms,
		"min_frame_ms": min_frame_ms,
		"p99_frame_ms": p99_frame_ms,
		"p999_frame_ms": p999_frame_ms,
		"over_16_7ms": over_16_7ms,
		"over_33_3ms": over_33_3ms,
		"over_50ms": over_50ms,
		"fastest_fps": fastest_fps,
		"slowest_fps": slowest_fps,
		"low_1pct_fps": low_1pct_fps,
		"low_0_1pct_fps": low_0_1pct_fps,
		"stddev_frame_ms": stddev_frame_ms,
		"interval_fps": interval_fps,
		"wall_fps": wall_fps,
		"avg_fps": avg_fps,
		"process_frames_delta": process_frames_delta,
		"drawn_frames_delta": drawn_frames_delta,
		"counter_ok": counter_ok,
		"process_avg_ms": process_avg_ms,
		"process_p95_ms": process_p95_ms,
	}


## Returns peak-minus-start deltas for system RAM, VRAM and static memory.
func _compute_memory_deltas() -> Dictionary:
	return {
		"sys_ram_delta": _mem_peak_sys_ram_used - _mem_start_sys_ram_used,
		"vram_delta": _mem_peak_vram_used - _mem_start_vram_used,
		"static_delta": _mem_peak_static_used - _mem_start_static_used,
	}


## Collects GPI backend name and SIMD/scalar dispatch counters for the result report.
func _collect_gpi_report_stats() -> Dictionary:
	var gpi_stats: Dictionary = {}
	var gpi_backend: String = "n/a"
	if Engine.has_method("get_gpi_dispatch_stats"):
		gpi_stats = Engine.call("get_gpi_dispatch_stats")
	if Engine.has_method("get_gpi_active_backend"):
		gpi_backend = str(Engine.call("get_gpi_active_backend"))
	return {
		"backend": gpi_backend,
		"simd_calls": int(gpi_stats.get("simd_calls", 0)),
		"scalar_calls": int(gpi_stats.get("scalar_calls", 0)),
		"simd_elements": int(gpi_stats.get("simd_elements", 0)),
	}


## Prints the ANIM_BENCH_MEM summary line.
func _print_mem_report(p_mem_deltas: Dictionary) -> void:
	var sys_ram_delta: int = int(p_mem_deltas["sys_ram_delta"])
	var vram_delta: int = int(p_mem_deltas["vram_delta"])
	var static_delta: int = int(p_mem_deltas["static_delta"])
	print("ANIM_BENCH_MEM sys_ram_start_bytes=%d sys_ram_peak_bytes=%d sys_ram_delta_bytes=%d vram_start_bytes=%d vram_peak_bytes=%d vram_delta_bytes=%d texture_peak_bytes=%d buffer_peak_bytes=%d static_start_bytes=%d static_peak_bytes=%d static_delta_bytes=%d mem_samples=%d" % [
		_mem_start_sys_ram_used, _mem_peak_sys_ram_used, sys_ram_delta,
		_mem_start_vram_used, _mem_peak_vram_used, vram_delta,
		_mem_peak_texture_used, _mem_peak_buffer_used,
		_mem_start_static_used, _mem_peak_static_used, static_delta,
		_mem_samples,
	])


## Prints the ANIM_BENCH_RESULT summary line.
func _print_result_report(p_metrics: Dictionary, p_gpi: Dictionary, p_mem_deltas: Dictionary) -> void:
	print("ANIM_BENCH_RESULT method=%s driver=%s adapter=%s threads=%s arm=%s thread_model=%s workers=%d modules=%s atlas=%d bone_batch=%s gpi_simd=%s gpi_backend=%s gpi_simd_calls=%d gpi_scalar_calls=%d gpi_simd_elements=%d gdr=%s profiler=%s instances=%d animated=%d skeletons=%d skinned_meshes=%d meshes=%d clip=%s shadows=%d lights=%d move=%d models=%d warmup_frames=%d warmup_s=%.3f frames=%d avg_fps=%.2f wall_fps=%.2f interval_fps=%.2f avg_frame_ms=%.2f median_frame_ms=%.2f p95_frame_ms=%.2f p99_frame_ms=%.2f p999_frame_ms=%.2f over16_7ms=%d over33_3ms=%d over50ms=%d min_frame_ms=%.2f max_frame_ms=%.2f fastest_fps=%.2f slowest_fps=%.2f low_1pct_fps=%.2f low_0_1pct_fps=%.2f stddev_frame_ms=%.2f sample_wall_s=%.3f process_frames_delta=%d drawn_frames_delta=%d counter_ok=%s time_process_avg_ms=%.3f time_process_p95_ms=%.3f draws=%d primitives=%d sys_ram_start_mb=%.1f sys_ram_peak_mb=%.1f sys_ram_delta_mb=%.1f vram_start_mb=%.1f vram_peak_mb=%.1f vram_delta_mb=%.1f tex_peak_mb=%.1f buf_peak_mb=%.1f static_start_mb=%.1f static_peak_mb=%.1f static_delta_mb=%.1f" % [
		RenderingServer.get_current_rendering_method(),
		RenderingServer.get_current_rendering_driver_name(),
		RenderingServer.get_video_adapter_name(),
		str(OS.has_feature("threads")),
		_arm_label,
		_thread_model_name(),
		_worker_count(),
		_threading_modules_string(),
		int(ProjectSettings.get_setting("rendering/skinning/skeleton_atlas_mode", 2)),
		str(bool(ProjectSettings.get_setting("rendering/skinning/bone_batch_upload", true))),
		_gpi_simd_state(),
		str(p_gpi["backend"]),
		int(p_gpi["simd_calls"]),
		int(p_gpi["scalar_calls"]),
		int(p_gpi["simd_elements"]),
		_gdr_state_string(),
		_profiler_state(),
		_instances,
		_animated_players,
		_skeletons,
		_skinned_meshes,
		_meshes,
		_clip,
		1 if _shadows else 0,
		_lights,
		1 if _move else 0,
		_use_models,
		_warmup_frames_used,
		_warmup_seconds_used,
		int(p_metrics["frames"]),
		float(p_metrics["avg_fps"]),
		float(p_metrics["wall_fps"]),
		float(p_metrics["interval_fps"]),
		float(p_metrics["avg_frame_ms"]),
		float(p_metrics["median_frame_ms"]),
		float(p_metrics["p95_frame_ms"]),
		float(p_metrics["p99_frame_ms"]),
		float(p_metrics["p999_frame_ms"]),
		int(p_metrics["over_16_7ms"]),
		int(p_metrics["over_33_3ms"]),
		int(p_metrics["over_50ms"]),
		float(p_metrics["min_frame_ms"]),
		float(p_metrics["max_frame_ms"]),
		float(p_metrics["fastest_fps"]),
		float(p_metrics["slowest_fps"]),
		float(p_metrics["low_1pct_fps"]),
		float(p_metrics["low_0_1pct_fps"]),
		float(p_metrics["stddev_frame_ms"]),
		float(p_metrics["wall_seconds"]),
		int(p_metrics["process_frames_delta"]),
		int(p_metrics["drawn_frames_delta"]),
		str(bool(p_metrics["counter_ok"])).to_lower(),
		float(p_metrics["process_avg_ms"]),
		float(p_metrics["process_p95_ms"]),
		RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME),
		RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME),
		_mb(_mem_start_sys_ram_used), _mb(_mem_peak_sys_ram_used), _mb(int(p_mem_deltas["sys_ram_delta"])),
		_mb(_mem_start_vram_used), _mb(_mem_peak_vram_used), _mb(int(p_mem_deltas["vram_delta"])),
		_mb(_mem_peak_texture_used), _mb(_mem_peak_buffer_used),
		_mb(_mem_start_static_used), _mb(_mem_peak_static_used), _mb(int(p_mem_deltas["static_delta"])),
	])


## Prints the final sun/camera diagnostic line when a sun exists.
func _print_sun_report() -> void:
	if _sun_light == null:
		return
	var sun_dir := -_sun_light.global_transform.basis.z.normalized()
	var cam_pos := _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	print("ANIM_BENCH_SUN pitch=%.3f azimuth=%.3f dir=(%.4f,%.4f,%.4f) camera=(%.3f,%.3f,%.3f) focus=(%.3f,%.3f,%.3f)" % [
		_sun_elevation, _sun_azimuth, sun_dir.x, sun_dir.y, sun_dir.z,
		cam_pos.x, cam_pos.y, cam_pos.z, _cam_focus.x, _cam_focus.y, _cam_focus.z,
	])


## Saves the final viewport frame to --shot and prints the ANIM_BENCH_SHOT line.
func _save_shot_report() -> void:
	if _shot_path == "":
		return
	var image := get_viewport().get_texture().get_image()
	if image == null:
		return
	var shot_err := image.save_png(_shot_path)
	print("ANIM_BENCH_SHOT path=%s size=%dx%d err=%d" % [_shot_path, image.get_width(), image.get_height(), shot_err])


## Prints the ANIM_BENCH_FLYBY_STABILITY JSON summary of per-phase frame and engine stat results.
func _report_flyby_stability() -> void:
	var phase_summaries := {}
	var motion_frames: Array = []
	for phase_key in ["top_settle", "spiral_down", "closeup_hold", "spiral_up"]:
		var phase_frames: Array = _flyby_phase_frames.get(phase_key, [])
		phase_summaries[phase_key] = _summarize_frame_times(phase_frames)
		if phase_key != "top_settle":
			motion_frames.append_array(phase_frames)
	phase_summaries["motion"] = _summarize_frame_times(motion_frames)
	var sample_summaries := {}
	for phase_key in ["top_settle", "spiral_down", "closeup_hold", "spiral_up"]:
		sample_summaries[phase_key] = _summarize_phase_samples(_flyby_phase_samples.get(phase_key, []))
	var stability := {
		"settle_seconds": _flyby_settle_seconds,
		"descent_seconds": _flyby_descent_seconds,
		"closeup_seconds": _flyby_closeup_seconds,
		"ascent_seconds": _flyby_ascent_seconds,
		"motion_seconds": _flyby_motion_seconds,
		"descent_turns": FLYBY_DESCENT_TURNS,
		"closeup_turns": FLYBY_CLOSEUP_TURNS,
		"ascent_turns": FLYBY_ASCENT_TURNS,
		"settle_excluded_from_motion": true,
		"phases": phase_summaries,
		"samples": sample_summaries,
	}
	print("ANIM_BENCH_FLYBY_STABILITY %s" % JSON.stringify(stability))


## Prints the ANIM_BENCH_ANIM_LOD_FINAL JSON summary when the engine exposes animation LOD stats.
func _report_anim_lod_final() -> void:
	if not Engine.has_method("get_gdr_animation_lod_stats"):
		return
	var final_stats: Dictionary = Engine.call("get_gdr_animation_lod_stats")
	var payload := {
		"profile": str(Engine.call("get_gdr_animation_lod_profile")) if Engine.has_method("get_gdr_animation_lod_profile") else "n/a",
		"stage_enabled": bool(Engine.call("is_gdr_stage_enabled", "gpu_animation_lod")) if Engine.has_method("is_gdr_stage_enabled") else false,
		"flyby": _flyby,
		"sample_seconds": _sample_seconds,
		"stats": final_stats,
	}
	print("ANIM_BENCH_ANIM_LOD_FINAL %s" % JSON.stringify(payload))


## Prints GPU transaction profiler summary/resource/event lines when gpu_txn is enabled.
func _emit_gpu_txn() -> void:
	if not _gpu_txn_enabled:
		return
	if _gpu_txn_profiler == null:
		print("ANIM_BENCH_GPU_TXN unavailable=1")
		return
	var summary: Dictionary = _gpu_txn_profiler.call("get_frame_summary")
	var counts: Dictionary = summary.get("counts", {})
	var bytes: Dictionary = summary.get("bytes", {})
	var drv: Dictionary = summary.get("driver_timings", {})
	var drv_dispatch: Dictionary = drv.get("dispatch", {})
	var drv_draw: Dictionary = drv.get("draw", {})
	var drv_buffer_write: Dictionary = drv.get("buffer_write", {})
	var drv_submit: Dictionary = drv.get("submit", {})
	var drv_graph: Dictionary = drv.get("graph_execute", {})
	print("ANIM_BENCH_GPU_TXN_LINE frame_id=%d complete=%s overflow_total=%d draw=%d draw_indexed=%d dispatch=%d buffer_update=%d buffer_update_direct=%d buffer_update_bytes=%d buffer_update_direct_bytes=%d submit=%d sync_wait=%d skeleton_upload_calls=%d skeleton_upload_bytes=%d drv_dispatch_est_us=%d drv_draw_est_us=%d drv_buffer_write_est_us=%d drv_submit_est_us=%d drv_graph_est_us=%d" % [
		int(summary.get("frame_id", -1)),
		str(summary.get("complete", false)).to_lower(),
		int(summary.get("overflow_total", -1)),
		int(counts.get("draw", -1)),
		int(counts.get("draw_indexed", -1)),
		int(counts.get("dispatch", -1)),
		int(counts.get("buffer_update", -1)),
		int(counts.get("buffer_update_direct", -1)),
		int(bytes.get("buffer_update", -1)),
		int(bytes.get("buffer_update_direct", -1)),
		int(counts.get("submit", -1)),
		int(counts.get("sync_wait", -1)),
		int(summary.get("skeleton_upload_calls", -1)),
		int(summary.get("skeleton_upload_bytes", -1)),
		int(drv_dispatch.get("est_us", -1)),
		int(drv_draw.get("est_us", -1)),
		int(drv_buffer_write.get("est_us", -1)),
		int(drv_submit.get("est_us", -1)),
		int(drv_graph.get("est_us", -1)),
	])
	if _gpu_txn_resources:
		var top: Array = summary.get("top_buffer_updates", [])
		var top_resolved: Array = []
		for entry in top:
			var details: Dictionary = _gpu_txn_profiler.call("get_resource_details", int(entry.get("resource_id", 0)))
			top_resolved.append({
				"resource_id": entry.get("resource_id", 0),
				"bytes": entry.get("bytes", 0),
				"count": entry.get("count", 0),
				"details": details,
			})
		summary["top_buffer_updates_resolved"] = top_resolved
	if _gpu_txn_events > 0:
		var events: Array = _gpu_txn_profiler.call("get_events", "all", _gpu_txn_events)
		summary["sampled_events"] = events
	print("ANIM_BENCH_GPU_TXN %s" % JSON.stringify(summary))


## Prints the RuntimeProfiler frame blob and top-node payload when profiling is enabled.
func _emit_profile() -> void:
	if not _profile_enabled:
		return
	if not Engine.has_singleton("RuntimeProfiler"):
		print("ANIM_BENCH_PROFILE unavailable=1")
		return
	var profiler = Engine.get_singleton("RuntimeProfiler")
	if profiler == null:
		print("ANIM_BENCH_PROFILE unavailable=1")
		return
	var blob = profiler.get_frame_profile_blob(_profile_min_total_us, _profile_max_nodes, false)
	var top_nodes = profiler.get_top_nodes(64, "all")
	var payload := {
		"blob": blob,
		"top_nodes": top_nodes,
	}
	print("ANIM_BENCH_PROFILE %s" % JSON.stringify(payload))


# --- SAT shadow prototype (opt-in --sat=1) ---------------------------------

## Recursively disables conventional shadow casting on GeometryInstance3D nodes under node and counts them.
func _sat_disable_avatar_shadows(node: Node) -> void:
	# Conventional shadow casting is replaced by the SAT quads in this arm.
	if node is GeometryInstance3D:
		(node as GeometryInstance3D).cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		_cast_shadow_disabled_count += 1
	for child in node.get_children():
		_sat_disable_avatar_shadows(child)


## Recursively caches GeometryInstance3D descendants under node into out.
func _collect_geometry_instances(node: Node, out: Array) -> void:
	# Caches GeometryInstance3D descendants for one avatar so SAT native/atlas
	# shadow tier switches do not recursively walk the node tree per toggle.
	if node is GeometryInstance3D:
		out.append(node)
	for child in node.get_children():
		_collect_geometry_instances(child, out)


## Switches one avatar between conventional casters and SAT atlas quads when its state changes.
func _sat_apply_avatar_real_state(p_index: int, p_real: bool) -> void:
	# Toggles one avatar between conventional casters (true) and SAT atlas
	# quads (false) only when its state actually changes, using the cached
	# GeometryInstance3D list built at SAT setup.
	var state := 1 if p_real else 0
	if _sat_avatar_real_state[p_index] == state:
		return
	_sat_avatar_real_state[p_index] = state
	_sat_shadow_toggle_count += 1
	var setting := GeometryInstance3D.SHADOW_CASTING_SETTING_ON if p_real else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var geometry_nodes: Array = _sat_avatar_geometry[p_index]
	for node_variant in geometry_nodes:
		(node_variant as GeometryInstance3D).cast_shadow = setting


## Returns the current directional shadow travel direction, defaulting to straight down.
func _sat_sun_light_dir() -> Vector3:
	# Current directional shadow travel direction (points from sun to ground).
	if _sun_light == null:
		return Vector3.DOWN
	return (-_sun_light.global_transform.basis.z).normalized()


## Disables SAT, waits for pending tasks, hides SAT nodes and logs a warning with p_reason.
func _sat_disable(p_reason: String) -> void:
	# Hides baked SAT nodes and turns off further SAT updates after a failure.
	_sat = false
	for entry in _sat_defs:
		var task_id := int((entry as Dictionary).get("task_id", -1))
		if task_id >= 0:
			WorkerThreadPool.wait_for_task_completion(task_id)
			(entry as Dictionary)["task_id"] = -1
		var node = (entry as Dictionary).get("node")
		if node != null:
			(node as MeshInstance3D).visible = false
	_sat_prewarm_tasks.clear()
	_sat_pending_uploads.clear()
	push_warning(p_reason)


## Classifies a light direction into the avatar's local atlas tile row and region radius.
func _sat_classify(p_inv_basis: Basis, meta: Dictionary, p_light_dir: Vector3) -> Vector2:
	# Returns (tile_row, region_radius) from the light direction in the
	# avatar's local frame (same local frame the atlas was baked in).
	var local_dir := (p_inv_basis * p_light_dir).normalized()
	var elev := rad_to_deg(asin(clampf(-local_dir.y, -1.0, 1.0)))
	var bands: Array = meta["bands"]
	var bi := bands.size() - 1
	for b in bands.size():
		if elev < float((bands[b] as Dictionary)["hi"]):
			bi = b
			break
	var orientations := int(meta["orientations"])
	var ori := int(round(atan2(local_dir.x, local_dir.z) / (TAU / float(orientations))))
	ori = posmod(ori, orientations)
	var row := bi * orientations + ori
	return Vector2(float(row), float((bands[bi] as Dictionary)["radius"]))


## Resolves shadow LOD tiers for all avatars through one engine batch call and records elapsed time.
func _sat_resolve_tiers_batch(p_cam_pos: Vector3) -> PackedInt32Array:
	# Classifies every avatar's shadow LOD level through one engine batch call
	# (same hysteresis semantics as resolve_sat_shadow_lod). Distances are
	# still computed here because the engine config owns only classification.
	var t0 := Time.get_ticks_usec()
	var n := _avatars.size()
	var distances := PackedFloat32Array()
	distances.resize(n)
	var origins := _sat_avatar_origin
	for i in n:
		distances[i] = p_cam_pos.distance_to(origins[i])
	var result: PackedInt32Array = Engine.call("resolve_sat_shadow_lod_batch", distances, _sat_avatar_tier)
	_sat_last_resolve_ms = float(Time.get_ticks_usec() - t0) / 1000.0
	return result


## Mirrors the engine shadow LOD configuration and derived per-atlas tint mapping into local caches.
func _sat_refresh_config_cache() -> void:
	# Mirrors the engine shadow LOD config into local caches for cheap HUD/log
	# formatting. Classification and tint colours still query the engine so
	# the engine config stays the single source of truth.
	_sat_tier_count = int(Engine.call("get_sat_shadow_lod_count"))
	_sat_atlas_map = Engine.call("get_sat_shadow_lod_atlas_map")
	_sat_tier_distances = Engine.call("get_sat_shadow_lod_distances")
	_sat_hysteresis = float(Engine.call("get_sat_shadow_lod_hysteresis"))
	_sat_tint_enabled = bool(Engine.call("is_sat_shadow_lod_tint_enabled"))
	_sat_opacity = float(Engine.call("get_sat_shadow_opacity"))
	_sat_tint_tier_by_atlas.resize(_sat_lod_count)
	_sat_tint_tier_by_atlas.fill(-1)
	for t in _sat_tier_count:
		var ai := int(_sat_atlas_map[t]) if t < _sat_atlas_map.size() else -1
		if ai >= 0 and ai < _sat_lod_count and _sat_tint_tier_by_atlas[ai] < 0:
			_sat_tint_tier_by_atlas[ai] = t


## Returns true when any shadow LOD level maps to p_atlas_lod.
func _sat_atlas_lod_referenced(p_atlas_lod: int) -> bool:
	# True when any shadow LOD level maps to this atlas LOD index; unreferenced
	# atlas entries are never prewarmed.
	for t in _sat_atlas_map.size():
		if int(_sat_atlas_map[t]) == p_atlas_lod:
			return true
	return false


## Returns true when shadow LOD level p_tier maps to engine directional shadows.
func _sat_level_has_native(p_tier: int) -> bool:
	# True when the given shadow LOD level maps to engine directional shadows.
	return p_tier >= 0 and p_tier < _sat_atlas_map.size() and int(_sat_atlas_map[p_tier]) < 0


## Returns the readable mapping label (native, atlasN or ?) for a shadow LOD level.
func _sat_level_label(p_tier: int) -> String:
	# Human-readable mapping for a shadow LOD level ("native" or "atlasN").
	if p_tier < 0 or p_tier >= _sat_atlas_map.size():
		return "?"
	var ai := int(_sat_atlas_map[p_tier])
	return "native" if ai < 0 else "atlas%d" % ai


## Returns true when the shadow LOD map mixes native-shadow levels with atlas levels.
func _sat_has_mixed_native_atlas() -> bool:
	# Trace/diagnostic flag kept as sat_hybrid for log compatibility: true when
	# the map mixes native-shadow levels with atlas levels.
	var native_count := 0
	for t in _sat_atlas_map.size():
		if int(_sat_atlas_map[t]) < 0:
			native_count += 1
	return native_count > 0 and native_count < _sat_atlas_map.size()


## Returns the effective debug tint colour for an atlas LOD entry, or black when disabled or unreferenced.
func _sat_entry_tint(p_atlas_lod: int) -> Color:
	# Effective display tint for one atlas entry, taken from the first shadow
	# LOD level mapped to that atlas LOD. Black when tinting is disabled or the
	# atlas LOD is unreferenced.
	if p_atlas_lod < 0 or p_atlas_lod >= _sat_tint_tier_by_atlas.size():
		return Color(0.0, 0.0, 0.0, 1.0)
	var tier := int(_sat_tint_tier_by_atlas[p_atlas_lod])
	if tier < 0:
		return Color(0.0, 0.0, 0.0, 1.0)
	return Engine.call("get_sat_shadow_lod_shadow_color", tier)


## Pushes current LOD tint colours into existing SAT materials (and the experimental tint palette where applicable).
func _sat_refresh_entry_tints() -> void:
	# Pushes the current engine LOD tint colours into every existing SAT
	# material (no geometry rebuild needed; runs on debug-tint toggle).
	_sat_tint_palette = _sat_make_tint_palette()
	for entry in _sat_defs:
		var mat = (entry as Dictionary).get("mat")
		if mat != null:
			(mat as ShaderMaterial).set_shader_parameter("lod_tint", _sat_entry_tint(int((entry as Dictionary)["lod"])))
			if _sat_rep != "bc4":
				(mat as ShaderMaterial).set_shader_parameter("tier_tints", _sat_tint_palette)


## Toggles engine debug LOD tinting, refreshes materials/HUD and logs the change.
func _sat_set_tint_enabled(p_enabled: bool) -> void:
	# Debug tint toggle: engine owns the state; materials refresh immediately.
	Engine.call("set_sat_shadow_lod_tint_enabled", p_enabled)
	_sat_tint_enabled = p_enabled
	_sat_refresh_entry_tints()
	print("ANIM_BENCH_SAT_TINT enabled=%d materials=%d" % [1 if p_enabled else 0, _sat_materials.size()])
	if _sat_tint_check != null:
		_sat_tint_check.set_pressed_no_signal(p_enabled)
	if _label != null:
		_refresh_label()


## Returns the compact HUD/log summary of shadow LOD mapping, bounds, hysteresis and tint state.
func _sat_config_summary() -> String:
	# Compact HUD/log summary of engine shadow LOD mapping, bounds and tint.
	if _sat_atlas_map.is_empty():
		return "shadow LODs: (none)"
	var parts: Array[String] = []
	for t in _sat_tier_count:
		parts.append("L%d:%s" % [t, _sat_level_label(t)])
	var bounds: Array[String] = []
	for d in _sat_tier_distances:
		bounds.append("%.1f" % float(d))
	return "shadow LODs: %s | bounds: %s m | hyst %.0f%% | debug tint: %s (F1)" % [
		" ".join(parts), ",".join(bounds), _sat_hysteresis * 100.0, "on" if _sat_tint_enabled else "off",
	]


## Returns the atlas LOD map as a comma-separated string.
func _sat_map_csv() -> String:
	# Compact machine-readable atlas map (e.g. "-1,-1,0,1") for logs.
	var parts: Array[String] = []
	for t in _sat_atlas_map.size():
		parts.append(str(int(_sat_atlas_map[t])))
	return ",".join(parts)


## Returns the shadow LOD distance boundaries as a comma-separated string.
func _sat_bounds_csv() -> String:
	# Compact machine-readable boundary list (metres) for logs.
	var parts: Array[String] = []
	for d in _sat_tier_distances:
		parts.append("%.1f" % float(d))
	return ",".join(parts)


## Returns the cached normalized band rect for row, or the full-unit rect when rects are unavailable or disabled.
func _sat_rect_for(meta: Dictionary, row: int, has_rects: bool) -> Vector4:
	if not has_rects or not _sat_use_rects:
		return Vector4(0.0, 0.0, 1.0, 1.0)
	var rects: Array = meta["rects"]
	if row < 0 or row >= rects.size():
		return Vector4(0.0, 0.0, 1.0, 1.0)
	var a = rects[row]
	return Vector4(float(a[0]), float(a[1]), float(a[2]), float(a[3]))


## Creates the 8x1 per-tier debug tint palette texture for experimental single-atlas shaders.
func _sat_make_tint_palette() -> ImageTexture:
	# 8x1 palette of per-shadow-tier debug tint colours for experimental
	# single-atlas shaders (tier is packed into UV2.y). Disabled tint colours
	# are black, matching the engine's get_sat_shadow_lod_shadow_color().
	var img := Image.create(8, 1, false, Image.FORMAT_RGBA8)
	for t in 8:
		var c := Color(0.0, 0.0, 0.0, 1.0)
		if Engine.has_method("get_sat_shadow_lod_shadow_color"):
			c = Engine.call("get_sat_shadow_lod_shadow_color", t)
		img.set_pixel(t, 0, Color(c.r, c.g, c.b, 1.0))
	return ImageTexture.create_from_image(img)


## Updates the HUD shadow-blur label text from _sat_softness_px.
func _sat_update_softness_label() -> void:
	if _sat_softness_label != null:
		_sat_softness_label.text = "Shadow blur: %.2f (texels @128)" % _sat_softness_px


## Applies a HUD blur change to _sat_softness_px and existing experimental materials.
func _sat_softness_changed(p_value: float) -> void:
	_sat_softness_px = maxf(0.0, p_value)
	_sat_update_softness_label()
	if _sat_rep != "bc4":
		for mat in _sat_materials:
			var scale := float(mat.get_meta("sat_soft_scale", 1.0))
			mat.set_shader_parameter("softness_texels", _sat_softness_px * scale)


## Applies a shadow opacity change to the engine setting and all SAT materials.
func _sat_opacity_changed(p_value: float) -> void:
	_sat_opacity = clampf(p_value, 0.0, 1.0)
	Engine.call("set_sat_shadow_opacity", _sat_opacity)
	for mat in _sat_materials:
		mat.set_shader_parameter("opacity", _sat_opacity)


## Builds the RGBAF atlas cell-rect map texture from metadata rows.
func _sat_make_rect_map(meta: Dictionary) -> ImageTexture:
	# Packed atlas cell rect map: one RGBAF texel per logical row holding the
	# frame-0 cell pixel rect [x, y, width, height]; frame f starts at x + f*w.
	var rects: Array = meta["atlas_rects"]
	var rows := int(meta["rows"])
	var img := Image.create(maxi(1, rows), 1, false, Image.FORMAT_RGBAF)
	for r in rows:
		var rect := [0.0, 0.0, 1.0, 1.0]
		if r < rects.size():
			var a = rects[r]
			rect = [float(a[0]), float(a[1]), float(a[2]), float(a[3])]
		img.set_pixel(r, 0, Color(rect[0], rect[1], rect[2], rect[3]))
	return ImageTexture.create_from_image(img)


## Returns the shader representation mode integer for the configured sat_rep (sdf/msdf/mtsdf variants).
func _sat_rep_mode() -> int:
	# Shader mode for experimental distance-field representations:
	# 1=SDF (R), 2=MSDF (RGB median), 3=MTSDF alpha in BC4 (R),
	# 4=MTSDF full RGBA (RGB median).
	match _sat_rep:
		"sdf":
			return 1
		"msdf":
			return 2
		"mtsdf_alpha":
			return 3
		"mtsdf", "mtsdf_full":
			return 4
		_:
			return 0


## Returns the per-LOD filename suffix for the active representation.
func _sat_lod_suffix(lod: int) -> String:
	# Per-LOD filename suffix; experimental representations append _<rep>
	# while the reference BC4 path keeps its original names.
	var suffix := ("_lod%d" % lod) if _sat_lods else ""
	if _sat_rep != "bc4":
		suffix += "_" + _sat_rep
	return suffix


## Loads and validates one atlas entry's metadata without loading pixel payload and returns its entry dictionary.
func _sat_load_entry(base: String, stem: String, clip: String, lod: int, suffix: String) -> Dictionary:
	# Metadata only; atlas payloads are loaded lazily/prewarmed for entries
	# that actually have avatars assigned after LOD classification.
	var meta_path := base.path_join("%s_%s%s.json" % [stem, clip, suffix])
	var png_path := base.path_join("%s_%s%s.png" % [stem, clip, suffix])
	var dds_path := base.path_join("%s_%s%s.dds" % [stem, clip, suffix])
	var vec_cells_path := meta_path.trim_suffix(".json") + ".cells.bin"
	var vec_segs_path := meta_path.trim_suffix(".json") + ".segments.bin"
	if _sat_rep == "vector":
		if not FileAccess.file_exists(meta_path) or not FileAccess.file_exists(vec_cells_path) or not FileAccess.file_exists(vec_segs_path):
			return {}
	else:
		if not FileAccess.file_exists(meta_path) or (not FileAccess.file_exists(png_path) and not FileAccess.file_exists(dds_path)):
			return {}
	var parsed = JSON.parse_string(FileAccess.get_file_as_string(meta_path))
	if parsed == null or not (parsed is Dictionary):
		return {}
	if str(parsed.get("layout", "")) != "packed_v1" or not parsed.has("atlas_rects"):
		push_warning("SAT atlas metadata is not packed_v1: %s" % meta_path)
		return {}
	return {
		"meta": parsed,
		"png_path": png_path,
		"dds_path": dds_path,
		"vector_cells_path": vec_cells_path,
		"vector_segments_path": vec_segs_path,
		"stream_key": "%s|%s|%d|%s" % [clip, stem, lod, _sat_rep],
		"texture": null,
		"image": null,
		"task_id": -1,
		"loaded_format": "",
		"prewarmed": false,
		"streamed": false,
		"lod": lod,
	}


## Reads/decodes one atlas image from explicit DDS/PNG paths, preferring BC4 DDS, and returns [image, format, bytes].
func _sat_read_atlas_image(p_dds_path: String, p_png_path: String) -> Array:
	# Reads/decodes one atlas on the calling thread from explicit paths (no
	# shared Dictionary access, so it is safe on WorkerThreadPool tasks).
	# Returns [Image, format] or [null, ""]; BC4 DDS is preferred.
	if _sat_use_dds and FileAccess.file_exists(p_dds_path):
		var bytes := FileAccess.get_file_as_bytes(p_dds_path)
		if bytes.size() > 0:
			var dds_img := Image.new()
			if dds_img.load_dds_from_buffer(bytes) == OK:
				return [dds_img, "dds", bytes.size()]
	if FileAccess.file_exists(p_png_path):
		var png_img := Image.load_from_file(p_png_path)
		if png_img != null:
			return [png_img, "png", 0]
	return [null, "", 0]


## Background worker that decodes one atlas image and publishes it in the prewarm result map under the mutex.
func _sat_prewarm_worker(p_entry_id: int, p_dds_path: String, p_png_path: String) -> void:
	# Background task: read/decode one atlas image only. Publishes the result
	# under the prewarm mutex for the main thread to upload at most one per frame.
	var result := _sat_read_atlas_image(p_dds_path, p_png_path)
	_sat_prewarm_mutex.lock()
	_sat_prewarm_images[p_entry_id] = result
	_sat_prewarm_mutex.unlock()


## Creates the GPU texture for a ready entry image, accounts VRAM, logs the load and returns success.
func _sat_upload_entry_atlas(p_entry_id: int, p_prewarmed: bool) -> bool:
	# Creates the GPU texture for an entry whose decoded Image is ready and
	# accounts its VRAM footprint. Main thread only.
	var entry: Dictionary = _sat_defs[p_entry_id]
	if entry.get("texture") != null:
		entry["image"] = null
		return true
	var img = entry.get("image")
	if img == null:
		return false
	var upload_t0 := Time.get_ticks_usec()
	var tex := ImageTexture.create_from_image(img as Image)
	if tex == null:
		entry["image"] = null
		_sat_disable("SAT atlas texture creation failed: %s" % String(entry["dds_path"]))
		return false
	var img_w := (img as Image).get_width()
	var img_h := (img as Image).get_height()
	var data_bytes := (img as Image).get_data().size()
	entry["texture"] = tex
	entry["image"] = null
	_sat_loaded_atlas_bytes += data_bytes
	_sat_uploaded_count += 1
	var upload_ms := float(Time.get_ticks_usec() - upload_t0) / 1000.0
	print("ANIM_BENCH_SAT_ATLAS_LOAD name=%s format=%s prewarmed=%d streamed=%d atlas=%dx%d mb=%.2f upload_ms=%.2f atlas_mb=%.1f" % [
		String(entry["name"]), String(entry["loaded_format"]), 1 if p_prewarmed else 0, 1 if bool(entry.get("streamed", false)) else 0,
		img_w, img_h, float(data_bytes) / (1024.0 * 1024.0), upload_ms, float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0),
	])
	return true


## Uploads direct-vector cell metadata and segment data as RGBAF textures for a vector-mode entry.
func _sat_upload_vector_entry_texture(p_entry_id: int) -> bool:
	# Uploads direct-vector cell metadata and segment data as RGBAF textures.
	# Prototype only: the shader evaluates all segments per fragment.
	var entry: Dictionary = _sat_defs[p_entry_id]
	if entry.get("texture") != null:
		return true
	var meta: Dictionary = entry["meta"]
	var cells_bytes := FileAccess.get_file_as_bytes(String(entry["vector_cells_path"]))
	var segs_bytes := FileAccess.get_file_as_bytes(String(entry["vector_segments_path"]))
	if cells_bytes.is_empty() or segs_bytes.is_empty():
		_sat_disable("SAT vector assets missing for %s" % String(entry["name"]))
		return false
	var upload_t0 := Time.get_ticks_usec()
	var cell_img := Image.create_from_data(int(meta["cells_count"]), 1, false, Image.FORMAT_RGBAF, cells_bytes)
	var seg_img := Image.create_from_data(int(meta["segments_w"]), int(meta["segments_h"]), false, Image.FORMAT_RGBAF, segs_bytes)
	if cell_img == null or seg_img == null:
		_sat_disable("SAT vector image creation failed for %s" % String(entry["name"]))
		return false
	var cell_tex := ImageTexture.create_from_image(cell_img)
	var seg_tex := ImageTexture.create_from_image(seg_img)
	if cell_tex == null or seg_tex == null:
		_sat_disable("SAT vector texture creation failed for %s" % String(entry["name"]))
		return false
	entry["texture"] = cell_tex
	entry["vector_cell_texture"] = cell_tex
	entry["vector_segment_texture"] = seg_tex
	entry["vector_segments_w"] = int(meta["segments_w"])
	entry["image"] = null
	var data_bytes := cells_bytes.size() + segs_bytes.size()
	_sat_loaded_atlas_bytes += data_bytes
	_sat_uploaded_count += 1
	var upload_ms := float(Time.get_ticks_usec() - upload_t0) / 1000.0
	print("ANIM_BENCH_SAT_ATLAS_LOAD name=%s format=vector prewarmed=0 streamed=0 atlas=%dx%d mb=%.2f upload_ms=%.2f atlas_mb=%.1f" % [
		String(entry["name"]), int(meta["segments_w"]), int(meta["segments_h"]),
		float(data_bytes) / (1024.0 * 1024.0), upload_ms, float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0),
	])
	return true


## Ensures an entry has a GPU atlas texture, consuming preload/prewarm results or loading synchronously as fallback.
func _sat_acquire_entry_texture(p_entry_id: int) -> bool:
	# Makes sure an entry has a GPU atlas texture. Uses a ready/pending prewarm
	# result when available; otherwise loads synchronously (small BC4 payload).
	var entry: Dictionary = _sat_defs[p_entry_id]
	if entry.get("texture") != null:
		return true
	if _sat_rep == "vector":
		return _sat_upload_vector_entry_texture(p_entry_id)
	if entry.get("image") != null:
		return _sat_upload_entry_atlas(p_entry_id, bool(entry.get("prewarmed", false)))
	var stream_key := String(entry.get("stream_key", ""))
	if stream_key != "":
		_sat_prewarm_mutex.lock()
		var cached = _sat_stream_preload_cache.get(stream_key)
		if cached != null:
			_sat_stream_preload_cache.erase(stream_key)
		_sat_prewarm_mutex.unlock()
		if cached != null and cached[0] != null:
			_sat_stream_ready.erase(stream_key)
			entry["image"] = cached[0]
			entry["loaded_format"] = String(cached[1])
			entry["prewarmed"] = true
			entry["streamed"] = true
			_sat_stream_hit_count += 1
			return _sat_upload_entry_atlas(p_entry_id, true)
	var task_id := int(entry.get("task_id", -1))
	if task_id >= 0:
		WorkerThreadPool.wait_for_task_completion(task_id)
		entry["task_id"] = -1
		_sat_prewarm_tasks.erase(p_entry_id)
		_sat_prewarm_mutex.lock()
		var result = _sat_prewarm_images.get(p_entry_id)
		_sat_prewarm_images.erase(p_entry_id)
		_sat_prewarm_mutex.unlock()
		if result != null and result[0] != null:
			entry["image"] = result[0]
			entry["loaded_format"] = String(result[1])
			entry["prewarmed"] = true
			return _sat_upload_entry_atlas(p_entry_id, true)
	var loaded := _sat_read_atlas_image(String(entry["dds_path"]), String(entry["png_path"]))
	if loaded[0] == null:
		_sat_disable("SAT atlas image load failed: %s" % String(entry["dds_path"]))
		return false
	entry["image"] = loaded[0]
	entry["loaded_format"] = String(loaded[1])
	entry["prewarmed"] = false
	return _sat_upload_entry_atlas(p_entry_id, false)


## Starts background decoding of a clip's referenced atlas images for all model slots without creating GPU textures.
func _sat_preload_clip_async(p_clip: String) -> void:
	# Starts background read/decode of one clip's referenced atlases (all
	# model slots × referenced atlas LODs) without touching current entries.
	# Mirrors streaming a newly needed animation set/character: worker threads
	# decode, cache holds decoded images until the clip switch consumes them,
	# and only then are GPU textures created/uploaded.
	if not _sat:
		return
	if _sat_rep == "vector":
		return
	var base := ProjectSettings.globalize_path(_sat_dir)
	var stems: Array[String] = []
	for slot in _sat_model_slots:
		stems.append(String(MODEL_PATHS[slot]).get_file().get_basename())
	var info: Dictionary = _sat_stream_clips.get(p_clip, {})
	if info.is_empty():
		info = {
			"total": 0,
			"done": 0,
			"bytes": 0,
			"start_usec": Time.get_ticks_usec(),
			"ready_logged": false,
		}
		_sat_stream_clips[p_clip] = info
	var queued := 0
	for lod in _sat_lod_count:
		if not _sat_atlas_lod_referenced(lod):
			continue
		var suffix := _sat_lod_suffix(lod)
		for slot in _sat_model_slots:
			var key := "%s|%s|%d|%s" % [p_clip, stems[slot], lod, _sat_rep]
			if _sat_stream_ready.has(key) or _sat_stream_pending_keys.has(key):
				continue
			var dds_path := base.path_join("%s_%s%s.dds" % [stems[slot], p_clip, suffix])
			var png_path := base.path_join("%s_%s%s.png" % [stems[slot], p_clip, suffix])
			if not FileAccess.file_exists(dds_path) and not FileAccess.file_exists(png_path):
				continue
			var task_id := WorkerThreadPool.add_task(_sat_preload_worker.bind(key, dds_path, png_path), false, "SAT clip preload")
			_sat_stream_pending_keys[key] = true
			_sat_stream_pending.append({ "key": key, "clip": p_clip, "task_id": task_id })
			info["total"] = int(info["total"]) + 1
			queued += 1
	print("ANIM_BENCH_SAT_STREAM_REQUEST clip=%s queued=%d total=%d" % [p_clip, queued, int(info["total"])])


## Background worker that decodes one atlas for clip preload and publishes it in the stream cache.
func _sat_preload_worker(p_key: String, p_dds_path: String, p_png_path: String) -> void:
	# Background worker for clip preload: decode one atlas image and publish
	# it in the stream cache under its clip|stem|lod key.
	var result := _sat_read_atlas_image(p_dds_path, p_png_path)
	_sat_prewarm_mutex.lock()
	_sat_stream_preload_cache[p_key] = result
	_sat_prewarm_mutex.unlock()


## Harvests completed clip preload tasks, publishes per-clip ready summaries and keeps decoded images cached.
func _sat_poll_stream_preload() -> void:
	# Main-thread pump for clip preload tasks: harvest completions, publish
	# per-clip streaming-ready summaries and leave decoded images cached for
	# the next _sat_switch_clip(). Does not upload GPU textures.
	if _sat_stream_pending.is_empty():
		return
	for i in range(_sat_stream_pending.size() - 1, -1, -1):
		var item: Dictionary = _sat_stream_pending[i]
		var task_id := int(item["task_id"])
		if not WorkerThreadPool.is_task_completed(task_id):
			continue
		WorkerThreadPool.wait_for_task_completion(task_id)
		var key := String(item["key"])
		var clip_key := String(item["clip"])
		_sat_stream_pending.remove_at(i)
		_sat_stream_pending_keys.erase(key)
		var info: Dictionary = _sat_stream_clips.get(clip_key, {})
		if not info.is_empty():
			info["done"] = int(info["done"]) + 1
			_sat_prewarm_mutex.lock()
			var result = _sat_stream_preload_cache.get(key)
			_sat_prewarm_mutex.unlock()
			if result != null and result[0] != null:
				_sat_stream_ready[key] = true
				if result.size() > 2:
					info["bytes"] = int(info["bytes"]) + int(result[2])
	for clip_variant in _sat_stream_clips.keys():
		var clip_key := String(clip_variant)
		var info: Dictionary = _sat_stream_clips[clip_key]
		if bool(info.get("ready_logged", false)):
			continue
		if int(info["total"]) > 0 and int(info["done"]) >= int(info["total"]):
			info["ready_logged"] = true
			var elapsed_ms := float(Time.get_ticks_usec() - int(info["start_usec"])) / 1000.0
			print("ANIM_BENCH_SAT_STREAM_READY clip=%s atlases=%d mb=%.2f elapsed_ms=%.2f" % [
				clip_key, int(info["total"]), float(int(info["bytes"])) / (1024.0 * 1024.0), elapsed_ms,
			])


## Harvests completed prewarm tasks, queues decoded images and uploads at most one atlas per frame.
func _sat_poll_prewarm() -> void:
	# Main-thread prewarm pump: harvest completed worker tasks, queue their
	# images, and upload at most one decoded atlas per frame.
	if _sat_defs.is_empty():
		return
	var start := Time.get_ticks_usec()
	for i in range(_sat_prewarm_tasks.size() - 1, -1, -1):
		var entry_id: int = _sat_prewarm_tasks[i]
		var entry: Dictionary = _sat_defs[entry_id]
		var task_id := int(entry.get("task_id", -1))
		if task_id < 0:
			_sat_prewarm_tasks.remove_at(i)
			continue
		if not WorkerThreadPool.is_task_completed(task_id):
			continue
		WorkerThreadPool.wait_for_task_completion(task_id)
		entry["task_id"] = -1
		_sat_prewarm_tasks.remove_at(i)
		_sat_prewarm_mutex.lock()
		var result = _sat_prewarm_images.get(entry_id)
		_sat_prewarm_images.erase(entry_id)
		_sat_prewarm_mutex.unlock()
		if result == null or result[0] == null:
			continue
		entry["image"] = result[0]
		entry["loaded_format"] = String(result[1])
		entry["prewarmed"] = true
		_sat_pending_uploads.append(entry_id)
	if not _sat_pending_uploads.is_empty():
		var upload_id: int = _sat_pending_uploads.pop_front()
		_sat_upload_entry_atlas(upload_id, true)
		if not _sat:
			return
	if not _sat_prewarm_done_logged and _sat_prewarm_tasks.is_empty() and _sat_pending_uploads.is_empty():
		_sat_prewarm_done_logged = true
		var elapsed_ms := float(Time.get_ticks_usec() - _sat_prewarm_start_usec) / 1000.0
		print("ANIM_BENCH_SAT_PREWARM done=1 prewarm=%d held=%d atlas_mb=%.1f elapsed_ms=%.2f poll_us=%d" % [
			1 if _sat_prewarm else 0, _sat_uploaded_count, float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0),
			elapsed_ms, Time.get_ticks_usec() - start,
		])


## Lazily acquires/creates an entry's texture, shader material and MeshInstance3D and assigns its override material.
func _sat_ensure_entry_ready(p_entry_id: int) -> bool:
	# Lazily acquires an entry's atlas texture, ShaderMaterial and MeshInstance3D
	# once; reused across later light/LOD rebuilds.
	var entry: Dictionary = _sat_defs[p_entry_id]
	var tex = entry.get("texture")
	if tex == null:
		if not _sat_acquire_entry_texture(p_entry_id):
			return false
		tex = entry.get("texture")
	var mat = entry.get("mat")
	if mat == null:
		var meta: Dictionary = entry["meta"]
		var new_mat := ShaderMaterial.new()
		new_mat.shader = _sat_shader
		var initial_offset := _sat_current_phase_offset if _animate and _sat_ref_player != null else 0.0
		var soft_scale := float(meta.get("tile", 128)) / 128.0
		new_mat.set_meta("sat_soft_scale", soft_scale)
		if _sat_rep == "vector":
			new_mat.set_shader_parameter("cell_map", entry["vector_cell_texture"])
			new_mat.set_shader_parameter("segment_map", entry["vector_segment_texture"])
			new_mat.set_shader_parameter("segments_w", int(entry["vector_segments_w"]))
			new_mat.set_shader_parameter("opacity", _sat_opacity)
			new_mat.set_shader_parameter("lod_tint", _sat_entry_tint(int(entry["lod"])))
			new_mat.set_shader_parameter("tier_tints", _sat_tint_palette)
			new_mat.set_shader_parameter("sat_frames", float(meta["frames"]))
			new_mat.set_shader_parameter("sat_phase_offset", initial_offset)
			new_mat.set_shader_parameter("softness_texels", _sat_softness_px * soft_scale)
		else:
			new_mat.set_shader_parameter("atlas", tex)
			new_mat.set_shader_parameter("atlas_size", Vector2(float(meta["atlas_w"]), float(meta["atlas_h"])))
			new_mat.set_shader_parameter("opacity", _sat_opacity)
			new_mat.set_shader_parameter("lod_tint", _sat_entry_tint(int(entry["lod"])))
			new_mat.set_shader_parameter("sat_frames", float(meta["frames"]))
			new_mat.set_shader_parameter("sat_phase_offset", initial_offset)
			new_mat.set_shader_parameter("rect_map", _sat_make_rect_map(meta))
			if _sat_rep != "bc4":
				new_mat.set_shader_parameter("rep_mode", _sat_rep_mode())
				new_mat.set_shader_parameter("pixel_range", float(meta.get("pixel_range", 8.0)))
				new_mat.set_shader_parameter("softness_texels", _sat_softness_px * soft_scale)
				new_mat.set_shader_parameter("soft_mode", _sat_soft_mode)
				new_mat.set_shader_parameter("tier_tints", _sat_tint_palette)
		entry["mat"] = new_mat
		mat = new_mat
		_sat_materials.append(new_mat)
		_sat_apply_terrain_material(new_mat, entry)
	var node = entry.get("node")
	if node == null:
		node = MeshInstance3D.new()
		(node as MeshInstance3D).name = String(entry["name"])
		(node as MeshInstance3D).cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		(node as MeshInstance3D).custom_aabb = _sat_custom_aabb
		(node as MeshInstance3D).visible = false
		add_child(node)
		entry["node"] = node
		entry["surface_built"] = false
	if not _sat_plain and (node as MeshInstance3D).material_override == null:
		(node as MeshInstance3D).material_override = mat
	return true


## Preallocates an entry's node and ArrayMesh surface without loading its atlas texture or material.
func _sat_prebuild_entry_surface(p_entry_id: int) -> void:
	# Preallocates the node + ArrayMesh surface for an entry without loading
	# its atlas texture/material. Moves fixed-slot buffer surface creation out
	# of the first zoom crossing (only textures/materials stay lazy).
	var entry: Dictionary = _sat_defs[p_entry_id]
	if bool(entry.get("surface_built", false)):
		return
	if entry.get("node") == null:
		var new_node := MeshInstance3D.new()
		new_node.name = String(entry["name"])
		new_node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		new_node.custom_aabb = _sat_custom_aabb
		new_node.visible = false
		add_child(new_node)
		entry["node"] = new_node
	_sat_ensure_entry_surface(entry)


## Returns true when two normalized band rects differ beyond the comparison epsilon.
func _sat_rect_differs(p_a: Vector4, p_b: Vector4) -> bool:
	# Exact-enough compare for cached normalized band rects (four quarter-pixel
	# quantized values derived from integer tile pixels).
	return absf(p_a.x - p_b.x) > 0.00001 or absf(p_a.y - p_b.y) > 0.00001 or absf(p_a.z - p_b.z) > 0.00001 or absf(p_a.w - p_b.w) > 0.00001


## Refreshes cached avatar world transforms and returns true when any basis or origin changed.
func _sat_refresh_avatar_transforms() -> bool:
	# Refreshes cached avatar world transforms for rotating/moving roots.
	# Returns true when any cached basis/origin changed so atlas rows and ground
	# quad axes can be rebuilt. The default static-crowd path never calls this.
	var changed := false
	for i in _avatars.size():
		var gt := _avatars[i].global_transform
		var inv := gt.basis.inverse()
		var ax := gt.basis.x.normalized()
		var az := gt.basis.z.normalized()
		if inv != _sat_avatar_inv_basis[i] or ax != _sat_avatar_ax[i] or az != _sat_avatar_az[i] or gt.origin != _sat_avatar_origin[i]:
			changed = true
		_sat_avatar_inv_basis[i] = inv
		_sat_avatar_ax[i] = ax
		_sat_avatar_az[i] = az
		_sat_avatar_origin[i] = gt.origin
	return changed


## Caches per-avatar transforms, geometry nodes, animation phases and the reference player/phase.
func _sat_compute_avatar_phases() -> void:
	# Captures each avatar's current animation phase and static transform once
	# (later light/camera rebuilds reuse these caches instead of querying the
	# scene tree per avatar; rotating/moving roots refresh them via
	# _sat_refresh_avatar_transforms() at scan cadence).
	_sat_avatar_phase.resize(_avatars.size())
	_sat_avatar_inv_basis.resize(_avatars.size())
	_sat_avatar_geometry.resize(_avatars.size())
	_sat_avatar_ax.resize(_avatars.size())
	_sat_avatar_az.resize(_avatars.size())
	_sat_avatar_origin.resize(_avatars.size())
	_sat_avatar_row.resize(_avatars.size())
	_sat_avatar_radius.resize(_avatars.size())
	_sat_avatar_rect.resize(_avatars.size())
	_sat_avatar_tier.resize(_avatars.size())
	_sat_avatar_tier.fill(-1)
	_sat_avatar_real_state.resize(_avatars.size())
	_sat_avatar_real_state.fill(-1)
	for i in _avatars.size():
		_sat_avatar_rect[i] = Vector4(0.0, 0.0, 1.0, 1.0)
		var gt := _avatars[i].global_transform
		_sat_avatar_inv_basis[i] = gt.basis.inverse()
		_sat_avatar_ax[i] = gt.basis.x.normalized()
		_sat_avatar_az[i] = gt.basis.z.normalized()
		_sat_avatar_origin[i] = gt.origin
		var players: Array[AnimationPlayer] = []
		_collect_nodes(_avatars[i], players)
		var geometry_nodes: Array = []
		_collect_geometry_instances(_avatars[i], geometry_nodes)
		_sat_avatar_geometry[i] = geometry_nodes
		var phase := 0.0
		var ref_ap: AnimationPlayer
		for p in players:
			var ap := p as AnimationPlayer
			if ap == null:
				continue
			if ap.current_animation_length > 0.0:
				phase = fposmod(ap.current_animation_position / ap.current_animation_length, 1.0)
				ref_ap = ap
				break
		_sat_avatar_phase[i] = phase
		if i == 0 and ref_ap != null:
			_sat_ref_player = ref_ap
			_sat_ref_phase0 = phase


## Resolves, validates and pushes the shadow LOD configuration (settings plus CLI overrides) to the engine.
func _sat_apply_engine_config() -> bool:
	# Resolves the effective shadow LOD config: engine project settings first,
	# then harness CLI overrides, then atlas-map validation against the loaded
	# atlas count. The final config is pushed back to the engine so resolution
	# and tint colours are always read from one engine-owned source of truth.
	if not Engine.has_method("get_sat_shadow_lod_config"):
		push_error("SAT requires the engine SAT shadow LOD config API (Engine.get_sat_shadow_lod_config missing)")
		return false
	var cfg: Dictionary = Engine.call("get_sat_shadow_lod_config")
	var distances: PackedFloat32Array = cfg.get("lod_distances", PackedFloat32Array())
	var atlas_map: PackedInt32Array = cfg.get("lod_atlas_map", PackedInt32Array())
	var tints: PackedColorArray = cfg.get("lod_tints", PackedColorArray())
	var hysteresis := float(cfg.get("hysteresis", 0.15))
	var explicit_map := false
	if _sat_hybrid:
		if not _shadows:
			push_error("SAT --sat_hybrid=1 requires --shadows=1")
			return false
		if not _sat_lods:
			push_error("SAT --sat_hybrid=1 requires --sat_lods=1 atlas entries")
			return false
	if _sat_shadow_map_given:
		atlas_map = _sat_shadow_map_arg
		explicit_map = true
	elif _sat_hybrid:
		# Legacy alias: LOD0 native, then one atlas level per configured atlas.
		atlas_map = PackedInt32Array([-1])
		for lod_i in _sat_lod_count:
			atlas_map.append(lod_i)
	if _sat_lod_distances_arg.size() > 0:
		if not explicit_map and not _sat_hybrid and _sat_lod_distances_arg.size() != atlas_map.size() - 1 and _sat_lod_distances_arg.size() == _sat_lod_count - 1:
			# Legacy pure-atlas invocation: boundaries match atlas LOD count.
			push_warning("SAT: --sat_lod_distances has %d entries matching the atlas LOD count; using pure-atlas shadow map [0..%d]" % [_sat_lod_distances_arg.size(), _sat_lod_count - 1])
			atlas_map = PackedInt32Array()
			for lod_i in _sat_lod_count:
				atlas_map.append(lod_i)
		distances = _sat_lod_distances_arg
	elif _sat_hybrid and distances.size() != atlas_map.size() - 1:
		# Legacy hybrid alias creates one native level plus one level per
		# atlas LOD; trim engine-default boundaries to that level count (and
		# extrapolate if there are more atlas LODs than default boundaries).
		var needed_bounds := atlas_map.size() - 1
		var legacy_distances := PackedFloat32Array()
		legacy_distances.resize(needed_bounds)
		for b in needed_bounds:
			if b < distances.size():
				legacy_distances[b] = distances[b]
			else:
				legacy_distances[b] = (legacy_distances[b - 1] if b > 0 else 18.0) * 2.0
		distances = legacy_distances
	if _sat_lod_tints_given:
		tints = _sat_lod_tints_arg
		if tints.size() != atlas_map.size():
			push_warning("SAT: --sat_lod_tints has %d colours for %d shadow LOD levels; missing levels use defaults" % [tints.size(), atlas_map.size()])
	var effective_hysteresis := hysteresis
	if _sat_hysteresis_arg >= 0.0:
		effective_hysteresis = _sat_hysteresis_arg
	elif _sat_hybrid and _sat_hybrid_hysteresis_arg >= 0.0:
		effective_hysteresis = _sat_hybrid_hysteresis_arg
	for t in atlas_map.size():
		var ai := int(atlas_map[t])
		if ai < -1:
			push_error("SAT shadow map level %d has invalid atlas index %d (use native or >= 0)" % [t, ai])
			return false
		if ai >= _sat_lod_count:
			if explicit_map or _sat_hybrid:
				push_error("SAT shadow map level %d references atlas LOD %d but only %d atlas LOD(s) are configured (--sat_lod_tiles)" % [t, ai, _sat_lod_count])
				return false
			push_warning("Engine shadow LOD map level %d references atlas LOD %d but only %d available; clamping to %d" % [t, ai, _sat_lod_count, _sat_lod_count - 1])
			atlas_map[t] = _sat_lod_count - 1
	var native_count := 0
	for t in atlas_map.size():
		if int(atlas_map[t]) < 0:
			native_count += 1
	if native_count > 0 and not _shadows:
		push_error("SAT shadow map uses native engine shadow levels (%d) but --shadows=0; enable shadows or use atlas-only mapping" % native_count)
		return false
	if not bool(Engine.call("set_sat_shadow_lod_config", distances, atlas_map, tints, effective_hysteresis)):
		push_error("Engine rejected SAT shadow LOD config (levels=%d boundaries=%d hysteresis=%.3f); distances must be strictly increasing positive with levels-1 entries" % [atlas_map.size(), distances.size(), effective_hysteresis])
		return false
	if _sat_lod_tint_enabled_arg >= 0:
		Engine.call("set_sat_shadow_lod_tint_enabled", _sat_lod_tint_enabled_arg == 1)
	if _sat_opacity_arg >= 0.0:
		Engine.call("set_sat_shadow_opacity", _sat_opacity_arg)
	_sat_refresh_config_cache()
	return true


## Checkbox callback forwarding debug tint toggle state.
func _sat_tint_toggled(p_pressed: bool) -> void:
	# Checkbox callback for debug LOD tinting.
	_sat_set_tint_enabled(p_pressed)


## Applies a live shadow LOD boundary slider change through the engine config and refreshes the HUD.
func _sat_boundary_changed(p_value: float, p_index: int) -> void:
	# Applies a live boundary change through the engine config; the next
	# camera-LOD rescan picks up new avatar levels without rebuilding surfaces
	# for avatars whose level did not change.
	if p_index < 0 or p_index >= _sat_tier_distances.size():
		return
	var distances: PackedFloat32Array = _sat_tier_distances.duplicate()
	distances[p_index] = snappedf(p_value, 0.1)
	if not bool(Engine.call("set_sat_shadow_lod_distances", distances)):
		_sat_sync_boundary_sliders()
		return
	_sat_refresh_config_cache()
	_sat_config_dirty = true
	_sat_sync_boundary_sliders()
	if _label != null:
		_refresh_label()


## Syncs boundary slider ranges, values and labels with the current engine LOD boundaries.
func _sat_sync_boundary_sliders() -> void:
	# Keeps boundary sliders/labels consistent with the engine config. Slider
	# ranges are clamped between neighbouring boundaries so values stay valid.
	for i in _sat_tier_distances.size():
		if i >= _sat_boundary_sliders.size():
			break
		var lower := 0.25
		if i > 0:
			lower = float(_sat_tier_distances[i - 1]) + 0.25
		var upper := 10000.0
		if i < _sat_tier_distances.size() - 1:
			upper = float(_sat_tier_distances[i + 1]) - 0.25
		var sl := _sat_boundary_sliders[i]
		# Setting min/max can clamp the current value, which would emit
		# value_changed and feed back into the config; block signals while
		# syncing so sliders only write the engine config on user drags.
		sl.set_block_signals(true)
		sl.min_value = lower
		sl.max_value = upper
		sl.step = 0.1
		sl.set_value_no_signal(clampf(float(_sat_tier_distances[i]), lower, upper))
		sl.set_block_signals(false)
		var lbl := _sat_boundary_labels[i]
		lbl.text = "LOD%d(%s) > LOD%d(%s): %.1f m" % [i, _sat_level_label(i), i + 1, _sat_level_label(i + 1), float(_sat_tier_distances[i])]


## Builds the bottom-left SAT debug panel (opacity/blur sliders, tint toggle, boundary sliders) once.
func _sat_build_hud() -> void:
	# Bottom-left SAT debug panel: opacity slider, debug tint toggle (also F1)
	# and one live slider per shadow LOD boundary. Only created with --hud=1.
	# Built once; clip reloads rebuild SAT entries without duplicating HUD.
	if _sat_hud_built:
		return
	var layer := CanvasLayer.new()
	add_child(layer)
	var view_h := get_viewport().get_visible_rect().size.y
	var base_y := maxf(58.0, view_h - 48.0)
	var slider := HSlider.new()
	slider.min_value = 0.0
	slider.max_value = 1.0
	slider.step = 0.01
	slider.value = _sat_opacity
	slider.focus_mode = Control.FOCUS_NONE
	slider.position = Vector2(24.0, base_y)
	slider.size = Vector2(260.0, 24.0)
	slider.value_changed.connect(_sat_opacity_changed)
	layer.add_child(slider)
	_sat_slider = slider
	var slider_label := Label.new()
	slider_label.text = "SAT shadow opacity"
	slider_label.position = Vector2(24.0, slider.position.y - 22.0)
	slider_label.add_theme_font_size_override("font_size", 14)
	slider_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	layer.add_child(slider_label)
	var soft_slider := HSlider.new()
	soft_slider.min_value = 0.0
	soft_slider.max_value = 4.0
	soft_slider.step = 0.05
	soft_slider.value = minf(maxf(_sat_softness_px, 0.0), 4.0)
	soft_slider.focus_mode = Control.FOCUS_NONE
	soft_slider.position = Vector2(320.0, base_y)
	soft_slider.size = Vector2(260.0, 24.0)
	soft_slider.value_changed.connect(_sat_softness_changed)
	layer.add_child(soft_slider)
	_sat_softness_slider = soft_slider
	var soft_label := Label.new()
	soft_label.position = Vector2(320.0, soft_slider.position.y - 22.0)
	soft_label.add_theme_font_size_override("font_size", 14)
	soft_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	layer.add_child(soft_label)
	_sat_softness_label = soft_label
	_sat_update_softness_label()
	var tint_check := CheckBox.new()
	tint_check.text = "Tint shadow LODs (debug, F1)"
	tint_check.button_pressed = _sat_tint_enabled
	tint_check.focus_mode = Control.FOCUS_NONE
	tint_check.position = Vector2(24.0, base_y - 64.0)
	tint_check.size = Vector2(300.0, 24.0)
	tint_check.toggled.connect(_sat_tint_toggled)
	layer.add_child(tint_check)
	_sat_tint_check = tint_check
	_sat_boundary_sliders.clear()
	_sat_boundary_labels.clear()
	var boundary_count := _sat_tier_distances.size()
	for i in boundary_count:
		var y := base_y - 98.0 - float(boundary_count - 1 - i) * 38.0
		var b_label := Label.new()
		b_label.position = Vector2(24.0, y - 18.0)
		b_label.add_theme_font_size_override("font_size", 13)
		b_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
		layer.add_child(b_label)
		var b_slider := HSlider.new()
		b_slider.step = 0.1
		b_slider.focus_mode = Control.FOCUS_NONE
		b_slider.position = Vector2(24.0, y)
		b_slider.size = Vector2(260.0, 20.0)
		b_slider.value_changed.connect(_sat_boundary_changed.bind(i))
		layer.add_child(b_slider)
		_sat_boundary_labels.append(b_label)
		_sat_boundary_sliders.append(b_slider)
	_sat_sync_boundary_sliders()
	_sat_hud_built = true


## Unloads current clip SAT textures, materials and stats while reusing nodes and surfaces for the next clip.
func _sat_cleanup_for_clip_reload() -> void:
	# Unloads the current clip's SAT content while REUSING existing
	# MeshInstance3D nodes and ArrayMesh surfaces to avoid node-tree churn.
	# (The former engine crash on runtime node hiding/removal/recreation was
	# fixed in Dependency::deleted_notify; in-place reuse remains the faster
	# clip-switch path.)
	for entry_variant in _sat_defs:
		var entry: Dictionary = entry_variant
		var task_id := int(entry.get("task_id", -1))
		if task_id >= 0:
			WorkerThreadPool.wait_for_task_completion(task_id)
			entry["task_id"] = -1
		var node = entry.get("node")
		if node != null and is_instance_valid(node):
			(node as MeshInstance3D).material_override = null
		entry["mat"] = null
		entry["texture"] = null
		entry["image"] = null
		entry["loaded_format"] = ""
		entry["prewarmed"] = false
		entry["streamed"] = false
	# Zero only the slots that were active in the old clip; surfaces stay built.
	var clears_by_entry: Array = []
	clears_by_entry.resize(_sat_defs.size())
	for e in _sat_defs.size():
		clears_by_entry[e] = []
	for i in _sat_avatar_entry.size():
		var old_e := _sat_avatar_entry[i]
		if old_e >= 0 and old_e < clears_by_entry.size():
			(clears_by_entry[old_e] as Array).append(i / _sat_model_slots)
	for e in _sat_defs.size():
		var clears: Array = clears_by_entry[e]
		var entry: Dictionary = _sat_defs[e]
		if not clears.is_empty() and bool(entry.get("surface_built", false)):
			_sat_apply_entry_slot_changes(entry, [], clears)
	_sat_entries.clear()
	_sat_materials.clear()
	_sat_prewarm_tasks.clear()
	_sat_pending_uploads.clear()
	_sat_prewarm_mutex.lock()
	_sat_prewarm_images.clear()
	_sat_prewarm_mutex.unlock()
	_sat_loaded_atlas_bytes = 0
	_sat_uploaded_count = 0
	_sat_used_summary = ""
	_sat_changed_slots = 0
	_sat_upload_regions = 0
	_sat_pending_camera_rebuild = false
	_sat_pending_transform_scan = false
	_sat_config_dirty = false
	_sat_rebuild_count = 0
	_sat_scan_count = 0
	_sat_current_phase_offset = 0.0
	_sat_applied_phase_offset = -1.0
	_sat_real_count = 0
	for i in _sat_avatar_entry.size():
		_sat_avatar_entry[i] = -1
		_sat_avatar_tier[i] = -1
		_sat_avatar_real_state[i] = -1


## Drops unused decoded preload images and ready flags for the active clip from the stream cache.
func _sat_drop_stream_cache_for_clip(p_clip: String) -> void:
	# After consuming active entries for the newly active clip, any remaining
	# preloaded LOD images for that same clip are unused (the per-entry prewarm
	# pipeline handles the other LODs). Drop them so decoded CPU image caches do
	# not accumulate across clip switches; prefetched images for other clips
	# remain available for their upcoming switch.
	var prefix := p_clip + "|"
	var dropped := 0
	_sat_prewarm_mutex.lock()
	for key_variant in _sat_stream_preload_cache.keys():
		if String(key_variant).begins_with(prefix):
			_sat_stream_preload_cache.erase(key_variant)
			dropped += 1
	_sat_prewarm_mutex.unlock()
	for key_variant in _sat_stream_ready.keys():
		if String(key_variant).begins_with(prefix):
			_sat_stream_ready.erase(key_variant)
	if dropped > 0:
		print("ANIM_BENCH_SAT_STREAM_DROP clip=%s unused_decoded=%d" % [p_clip, dropped])


## Queues background atlas prewarm tasks (or consumes stream-cached images) for the current clip.
func _sat_queue_prewarm_tasks() -> void:
	# Queues background decode/prewarm for the current clip's referenced atlas
	# entries that are not yet uploaded. Used at startup and after clip switch.
	_sat_prewarm_start_usec = Time.get_ticks_usec()
	_sat_prewarm_done_logged = false
	_sat_prewarm_tasks.clear()
	_sat_pending_uploads.clear()
	if _sat_rep == "vector":
		_sat_prewarm_done_logged = true
		return
	_sat_prewarm_mutex.lock()
	_sat_prewarm_images.clear()
	_sat_prewarm_mutex.unlock()
	if not _sat_prewarm:
		_sat_prewarm_done_logged = true
		return
	for lod in range(_sat_lod_count - 1, -1, -1):
		if not _sat_atlas_lod_referenced(lod):
			continue
		for slot in _sat_model_slots:
			var entry_id := slot * _sat_lod_count + lod
			var entry: Dictionary = _sat_defs[entry_id]
			if entry.get("texture") != null or int(entry.get("task_id", -1)) >= 0:
				continue
			var stream_key := String(entry.get("stream_key", ""))
			if stream_key != "":
				_sat_prewarm_mutex.lock()
				var cached = _sat_stream_preload_cache.get(stream_key)
				if cached != null:
					_sat_stream_preload_cache.erase(stream_key)
				_sat_prewarm_mutex.unlock()
				if cached != null and cached[0] != null:
					_sat_stream_ready.erase(stream_key)
					entry["image"] = cached[0]
					entry["loaded_format"] = String(cached[1])
					entry["prewarmed"] = true
					entry["streamed"] = true
					_sat_stream_hit_count += 1
					_sat_pending_uploads.append(entry_id)
					continue
			var task_id := WorkerThreadPool.add_task(_sat_prewarm_worker.bind(entry_id, String(entry["dds_path"]), String(entry["png_path"])), false, "SAT atlas prewarm")
			entry["task_id"] = task_id
			_sat_prewarm_tasks.append(entry_id)


## Switches the active animation clip at runtime, reloading SAT atlases, retargeting players and rebuilding quads.
func _sat_switch_clip(p_clip: String) -> bool:
	# Runtime clip switch: validates the new clip's atlases, retargets every
	# AnimationPlayer, unloads old clip textures/material while reusing nodes
	# and surfaces, applies new clip metadata, rebuilds active quads (consuming
	# streamed/preloaded atlas images) and queues prewarm for remaining LODs.
	var t0 := Time.get_ticks_usec()
	if p_clip == _clip:
		return _sat
	if not _sat:
		_clip = p_clip
		_reconfigure_all_avatar_animations()
		return false
	var base := ProjectSettings.globalize_path(_sat_dir)
	var stems: Array[String] = []
	for slot in _sat_model_slots:
		stems.append(String(MODEL_PATHS[slot]).get_file().get_basename())
	var loaded_list: Array = []
	for slot in _sat_model_slots:
		for lod in _sat_lod_count:
			var suffix := _sat_lod_suffix(lod)
			var loaded := _sat_load_entry(base, stems[slot], p_clip, lod, suffix)
			if loaded.is_empty():
				push_warning("SAT atlas missing for clip %s: %s%s; clip switch aborted" % [p_clip, stems[slot], suffix])
				return false
			loaded_list.append(loaded)
	if loaded_list.size() != _sat_defs.size():
		push_warning("SAT clip switch entry count mismatch (%d vs %d)" % [loaded_list.size(), _sat_defs.size()])
		return false
	var streamed_before := _sat_stream_hit_count
	_sat_cleanup_for_clip_reload()
	_clip = p_clip
	_reconfigure_all_avatar_animations()
	for e in _sat_defs.size():
		var entry: Dictionary = _sat_defs[e]
		var loaded: Dictionary = loaded_list[e]
		var lod := int(entry["lod"])
		var slot := int(entry["slot"])
		entry["meta"] = loaded["meta"]
		entry["png_path"] = loaded["png_path"]
		entry["dds_path"] = loaded["dds_path"]
		entry["stream_key"] = loaded["stream_key"]
		entry["name"] = "SAT_%s_%s_lod%d" % [stems[slot], p_clip, lod]
	_sat_compute_avatar_phases()
	if not _sat_rebuild(true, _sat_light_dir, true, false):
		return false
	var active_streamed := _sat_stream_hit_count - streamed_before
	_sat_queue_prewarm_tasks()
	var queued_streamed := _sat_stream_hit_count - streamed_before - active_streamed
	_sat_drop_stream_cache_for_clip(p_clip)
	var elapsed_ms := float(Time.get_ticks_usec() - t0) / 1000.0
	var active_entries := 0
	for ent in _sat_entries:
		if ent is Dictionary and not (ent as Dictionary).is_empty():
			active_entries += 1
	print("ANIM_BENCH_SAT_CLIP_SWITCH clip=%s sat=%d active_entries=%d streamed=%d streamed_prewarm=%d atlas_mb=%.2f elapsed_ms=%.2f" % [
		_clip, 1 if _sat else 0, active_entries, active_streamed, queued_streamed,
		float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0), elapsed_ms,
	])
	return _sat


## Verifies SAT and avatar animation phase state for one animation-change test step and logs the check.
func _anim_change_verify(p_step: String) -> void:
	# Verifies SAT shadow phase state against the reference AnimationPlayer
	# and every avatar AnimationPlayer at the current instant. Logs one
	# ANIM_BENCH_ANIM_CHANGE_CHECK line and accumulates failures.
	_anim_change_checks += 1
	var ok := true
	var ref_phase := -1.0
	if _sat_ref_player != null and _sat_ref_player.current_animation_length > 0.0:
		ref_phase = fposmod(_sat_ref_player.current_animation_position / _sat_ref_player.current_animation_length, 1.0)
	var expected_offset := 0.0
	if _animate and _sat_ref_player != null:
		expected_offset = fposmod(ref_phase - _sat_ref_phase0, 1.0) if ref_phase >= 0.0 else 0.0
	var uniform_mismatch := 0
	if _sat:
		if _sat_ref_player == null:
			ok = false
		if absf(fposmod(_sat_current_phase_offset - expected_offset + 0.5, 1.0) - 0.5) > 0.002:
			ok = false
		for ent in _sat_entries:
			if ent is Dictionary and not (ent as Dictionary).is_empty():
				var mat := ent["mat"] as ShaderMaterial
				if mat != null:
					var got := float(mat.get_shader_parameter("sat_phase_offset"))
					if absf(fposmod(got - expected_offset + 0.5, 1.0) - 0.5) > 0.002:
						uniform_mismatch += 1
	if uniform_mismatch > 0:
		ok = false
	var phase_mismatches := 0
	for i in _avatar_players.size():
		var players: Array = _avatar_players[i]
		if players.is_empty():
			continue
		var player := players[0] as AnimationPlayer
		if player == null or player.current_animation_length <= 0.0:
			continue
		var phase := fposmod(player.current_animation_position / player.current_animation_length, 1.0)
		var expected_phase := fposmod(float(_sat_avatar_phase[i]) + expected_offset, 1.0) if i < _sat_avatar_phase.size() else 0.0
		if absf(fposmod(phase - expected_phase + 0.5, 1.0) - 0.5) > 0.005:
			phase_mismatches += 1
	if phase_mismatches > 0:
		ok = false
	if not ok:
		_anim_change_failures += 1
	print("ANIM_BENCH_ANIM_CHANGE_CHECK step=%s clip=%s ok=%d ref_phase=%.4f sat_offset=%.4f expected_offset=%.4f uniform_mismatch=%d phase_mismatches=%d" % [
		p_step, _clip, 1 if ok else 0, ref_phase, _sat_current_phase_offset, expected_offset, uniform_mismatch, phase_mismatches,
	])


## Sets playback speed scale on every configured avatar AnimationPlayer.
func _set_all_players_speed_scale(p_scale: float) -> void:
	# Sets playback speed on every configured avatar AnimationPlayer (runtime
	# animation-change test; anim_speed applies the same value at startup).
	for i in _avatar_players.size():
		var players: Array = _avatar_players[i]
		for player_variant in players:
			var player := player_variant as AnimationPlayer
			if player != null:
				player.speed_scale = p_scale


## Advances every avatar AnimationPlayer by a normalized clip phase offset while preserving relative phases.
func _seek_all_players_normalized_offset(p_delta: float) -> void:
	# Advances every avatar AnimationPlayer by the same normalized clip phase,
	# preserving relative per-avatar phase offsets.
	for i in _avatar_players.size():
		var players: Array = _avatar_players[i]
		for player_variant in players:
			var player := player_variant as AnimationPlayer
			if player == null or player.current_animation_length <= 0.0:
				continue
			var length := player.current_animation_length
			var phase := fposmod(player.current_animation_position / length + p_delta, 1.0)
			player.seek(phase * length, true)


## Drives the scripted runtime animation-change test schedule, clip switches and phase checks.
func _run_anim_change_test(p_now_usec: int) -> void:
	# Scripted runtime animation-change test (--anim_change_test=1): pause,
	# verify hold, speed 2x, normalized seek, normal speed, then switch clips
	# Idle -> Run -> Walk (reloading clip atlases), verifying SAT phase sync at
	# each step. Requires ~4 s of sample time and baked Walk/Idle/Run atlases.
	if not _anim_change_test or not _sampling or _reported or _anim_change_done:
		return
	if _anim_change_start_usec == 0:
		_anim_change_start_usec = p_now_usec
	var elapsed := float(p_now_usec - _anim_change_start_usec) / 1000000.0
	var schedule := [0.25, 0.75, 1.25, 1.75, 2.25, 2.75, 3.25, 3.75]
	while _anim_change_step < schedule.size() and elapsed >= float(schedule[_anim_change_step]):
		var step := _anim_change_step
		_anim_change_step += 1
		match step:
			0:
				_anim_change_verify("before_pause")
				_set_all_players_speed_scale(0.0)
				_anim_change_pause_phase = -1.0
				if _sat_ref_player != null and _sat_ref_player.current_animation_length > 0.0:
					_anim_change_pause_phase = fposmod(_sat_ref_player.current_animation_position / _sat_ref_player.current_animation_length, 1.0)
				var pause_phase_text := "%.4f" % _anim_change_pause_phase
				print("ANIM_BENCH_ANIM_CHANGE action=pause_players speed=0.0 clip=%s ref_phase=%s" % [_clip, pause_phase_text])
				_sat_preload_clip_async("Idle")
			1:
				var hold_ok := false
				if _sat_ref_player != null and _sat_ref_player.current_animation_length > 0.0 and _anim_change_pause_phase >= 0.0:
					var cur := fposmod(_sat_ref_player.current_animation_position / _sat_ref_player.current_animation_length, 1.0)
					hold_ok = absf(cur - _anim_change_pause_phase) < 0.002
				_anim_change_verify("paused_hold")
				if not hold_ok:
					_anim_change_failures += 1
					print("ANIM_BENCH_ANIM_CHANGE hold_failed=1")
				_set_all_players_speed_scale(2.0)
				print("ANIM_BENCH_ANIM_CHANGE action=fast_players speed=2.0 clip=%s hold_ok=%d" % [_clip, 1 if hold_ok else 0])
				_sat_preload_clip_async("Run")
			2:
				_anim_change_verify("fast_advance")
				_seek_all_players_normalized_offset(0.3)
				print("ANIM_BENCH_ANIM_CHANGE action=seek_normalized delta=0.30 clip=%s" % _clip)
				_sat_preload_clip_async("Walk")
			3:
				_anim_change_verify("after_seek")
				_set_all_players_speed_scale(1.0)
				print("ANIM_BENCH_ANIM_CHANGE action=normal_speed speed=1.0 clip=%s" % _clip)
			4:
				_anim_change_verify("before_clip_idle")
				_sat_switch_clip("Idle")
				print("ANIM_BENCH_ANIM_CHANGE action=switch_clip clip=Idle sat=%d" % [1 if _sat else 0])
			5:
				_anim_change_verify("clip_idle")
				_sat_switch_clip("Run")
				print("ANIM_BENCH_ANIM_CHANGE action=switch_clip clip=Run sat=%d" % [1 if _sat else 0])
			6:
				_anim_change_verify("clip_run")
				_sat_switch_clip("Walk")
				print("ANIM_BENCH_ANIM_CHANGE action=switch_clip clip=Walk sat=%d" % [1 if _sat else 0])
			7:
				_anim_change_verify("clip_walk")
				_anim_change_done = true
				print("ANIM_BENCH_ANIM_CHANGE_DONE checks=%d failures=%d clip=%s ok=%d" % [
					_anim_change_checks, _anim_change_failures, _clip, 1 if _anim_change_failures == 0 else 0,
				])


## Initialises the SAT shadow prototype: loads shader/metadata, applies engine config, prebuilds surfaces and starts prewarm.
func _sat_setup() -> void:
	if not _sat:
		return
	if _sun_light == null:
		_sat = false
		return
	_sat_light_dir = _sat_sun_light_dir()
	var base := ProjectSettings.globalize_path(_sat_dir)
	_sat_model_slots = mini(_use_models, MODEL_PATHS.size())
	_sat_model_slots = mini(_sat_model_slots, maxi(1, _avatars.size()))
	if _sat_model_slots < 1:
		_sat = false
		return
	var shader_path := "res://sat/sat_shadow.gdshader"
	if _terrain_enabled:
		if _sat_rep == "vector":
			shader_path = "res://sat/sat_shadow_terrain_vector.gdshader"
		elif _sat_rep != "bc4":
			shader_path = "res://sat/sat_shadow_terrain_distance.gdshader"
		else:
			shader_path = "res://sat/sat_shadow_terrain.gdshader"
	elif _sat_rep == "vector":
		shader_path = "res://sat/sat_shadow_vector.gdshader"
	elif _sat_rep != "bc4":
		shader_path = "res://sat/sat_shadow_distance.gdshader"
	_sat_shader = load(shader_path) as Shader
	if _sat_shader == null:
		push_warning("SAT shader missing; disabling SAT")
		_sat = false
		return
	_sat_lod_count = _sat_lod_tiles.size() if _sat_lods else 1
	if not _sat_apply_engine_config():
		_sat = false
		return
	_sat_tint_palette = _sat_make_tint_palette()
	var stems: Array[String] = []
	for slot in _sat_model_slots:
		stems.append(String(MODEL_PATHS[slot]).get_file().get_basename())
	# Metadata only; atlas images, materials and nodes are created lazily for
	# the (model, LOD) entries that actually have avatars assigned and reused
	# across later camera/light rebuilds.
	_sat_defs.clear()
	_sat_loaded_atlas_bytes = 0
	_sat_uploaded_count = 0
	_sat_current_phase_offset = 0.0
	_sat_applied_phase_offset = -1.0
	_sat_pending_camera_rebuild = false
	_sat_rebuild_count = 0
	for slot in _sat_model_slots:
		for lod in _sat_lod_count:
			var suffix := _sat_lod_suffix(lod)
			var loaded := _sat_load_entry(base, stems[slot], _clip, lod, suffix)
			if loaded.is_empty():
				push_warning("SAT atlas missing for %s (%s)%s; disabling SAT" % [stems[slot], _clip, suffix])
				_sat = false
				return
			loaded["slot"] = slot
			loaded["name"] = "SAT_%s_%s_lod%d" % [stems[slot], _clip, lod]
			loaded["mat"] = null
			loaded["node"] = null
			loaded["surface_built"] = false
			loaded["mesh_capacity"] = (_avatars.size() + _sat_model_slots - 1 - slot) / _sat_model_slots
			_sat_defs.append(loaded)
	_sat_compute_avatar_phases()
	# Fixed generous world AABB for the preallocated in-place SAT surfaces
	# (their initial vertex buffer is degenerate/zero, so the mesh AABB must
	# not be derived from it).
	var aabb_min := Vector3(INF, 0.0, INF)
	var aabb_max := Vector3(-INF, 0.0, -INF)
	for origin in _sat_avatar_origin:
		aabb_min.x = minf(aabb_min.x, origin.x)
		aabb_min.z = minf(aabb_min.z, origin.z)
		aabb_max.x = maxf(aabb_max.x, origin.x)
		aabb_max.z = maxf(aabb_max.z, origin.z)
	if _sat_avatar_origin.is_empty():
		aabb_min = Vector3(-1.0, 0.0, -1.0)
		aabb_max = Vector3(1.0, 0.0, 1.0)
	if _terrain_enabled:
		var half_extent := _terrain_size * 0.5 + 2.0
		var terrain_y_min := _terrain_min_height - 2.0
		var terrain_y_height := (_terrain_max_height - _terrain_min_height) + 4.0
		_sat_custom_aabb = AABB(Vector3(-half_extent, terrain_y_min, -half_extent), Vector3(half_extent * 2.0, terrain_y_height, half_extent * 2.0))
	else:
		_sat_custom_aabb = AABB(Vector3(aabb_min.x - 32.0, -1.0, aabb_min.z - 32.0), Vector3(aabb_max.x - aabb_min.x + 64.0, 2.0, aabb_max.z - aabb_min.z + 64.0))
	for entry_id in _sat_defs.size():
		var entry_def: Dictionary = _sat_defs[entry_id]
		if _sat_atlas_lod_referenced(int(entry_def["lod"])):
			_sat_prebuild_entry_surface(entry_id)
	if not _sat_rebuild(true, _sat_light_dir, true, false):
		return
	_sat_queue_prewarm_tasks()
	if _hud_visible:
		_sat_build_hud()
	print("ANIM_BENCH_SAT_CONFIG count=%d map=%s bounds=%s hysteresis=%.2f tint=%d tints=%s" % [
		_sat_tier_count, _sat_map_csv(), _sat_bounds_csv(), _sat_hysteresis, 1 if _sat_tint_enabled else 0, str(Engine.call("get_sat_shadow_lod_tints")),
	])
	if _terrain_enabled:
		print("ANIM_BENCH_SAT_TERRAIN enabled=1 grid=%d terrain_cells=%d heightmap=%dx%d extent=%.1f amplitude=%.2f min_y=%.2f max_y=%.2f" % [
			TERRAIN_SAT_GRID_RESOLUTION, _terrain_resolution, _terrain_width, _terrain_width, _terrain_size,
			_terrain_height_amplitude, _terrain_min_height, _terrain_max_height,
		])
	print("ANIM_BENCH_SAT_READY enabled=1 avatars=%d models=%d lods=%d tiers=%d mixed=%d clip=%s light_dir=(%.3f,%.3f,%.3f) opacity=%.2f rects=%s cpu_update=%s layout=packed_v1 prewarm=%d atlas_mb=%.1f used=[%s]" % [
		_avatars.size(), _sat_model_slots, _sat_lod_count, _sat_tier_count, 1 if _sat_has_mixed_native_atlas() else 0, _clip, _sat_light_dir.x, _sat_light_dir.y, _sat_light_dir.z, _sat_opacity,
		str(_sat_use_rects).to_lower(), str(_sat_cpu_update).to_lower(), 1 if _sat_prewarm else 0,
		float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0), _sat_used_summary.strip_edges(),
	])


## Applies the shared terrain heightfield and the entry's per-slot state texture to a SAT material.
func _sat_apply_terrain_material(p_mat: ShaderMaterial, p_entry: Dictionary) -> void:
	if not _terrain_enabled:
		return
	p_mat.set_shader_parameter("slot_state", p_entry.get("slot_state_texture"))
	p_mat.set_shader_parameter("heightmap", _terrain_heightmap)
	p_mat.set_shader_parameter("terrain_size", Vector2(_terrain_size, _terrain_size))
	p_mat.set_shader_parameter("terrain_min", _terrain_min_xz)
	p_mat.set_shader_parameter("terrain_cell", _terrain_cell)
	p_mat.set_shader_parameter("terrain_resolution", float(_terrain_resolution))
	p_mat.set_shader_parameter("terrain_bias", 0.04)


## Preallocates a terrain-mode SAT entry: shared static slot grid mesh plus per-entry slot state texture.
func _sat_ensure_terrain_entry_surface(p_entry: Dictionary) -> void:
	var node := p_entry["node"] as MeshInstance3D
	var cap := int(p_entry["mesh_capacity"])
	var mesh = _sat_terrain_meshes.get(cap)
	if mesh == null:
		mesh = _sat_build_terrain_slot_mesh(cap)
		_sat_terrain_meshes[cap] = mesh
	node.mesh = mesh as ArrayMesh
	var image := Image.create(cap, 2, false, Image.FORMAT_RGBAF)
	image.fill(Color(0.0, 0.0, 0.0, 0.0))
	var state_texture := ImageTexture.create_from_image(image)
	p_entry["slot_state_image"] = image
	p_entry["slot_state_texture"] = state_texture
	p_entry["surface_built"] = true
	p_entry["surface_terrain"] = true
	var material = p_entry.get("mat")
	if material != null:
		_sat_apply_terrain_material(material as ShaderMaterial, p_entry)


## Builds the shared static slot-grid mesh for terrain SAT shadows (one grid per fixed avatar slot).
func _sat_build_terrain_slot_mesh(p_capacity: int) -> ArrayMesh:
	var resolution := TERRAIN_SAT_GRID_RESOLUTION
	var side := resolution + 1
	var vertices_per_slot := side * side
	var indices_per_slot := resolution * resolution * 6
	var vertex_count := p_capacity * vertices_per_slot
	var vertices := PackedVector3Array()
	vertices.resize(vertex_count)
	var uvs := PackedVector2Array()
	uvs.resize(vertex_count)
	var indices := PackedInt32Array()
	indices.resize(p_capacity * indices_per_slot)
	for slot in p_capacity:
		var vertex_base := slot * vertices_per_slot
		for iz in side:
			var v := float(iz) / float(resolution)
			var row_base := vertex_base + iz * side
			for ix in side:
				var u := float(ix) / float(resolution)
				vertices[row_base + ix] = Vector3(u, v, float(slot))
				uvs[row_base + ix] = Vector2(u, v)
		var index_base := slot * indices_per_slot
		for iz in resolution:
			var row0 := vertex_base + iz * side
			var row1 := row0 + side
			for ix in resolution:
				var v00 := row0 + ix
				var v10 := v00 + 1
				var v01 := row1 + ix
				var v11 := v01 + 1
				var ib := index_base + ((iz * resolution + ix) * 6)
				indices[ib] = v00
				indices[ib + 1] = v01
				indices[ib + 2] = v11
				indices[ib + 3] = v00
				indices[ib + 4] = v11
				indices[ib + 5] = v10
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


## Preallocates one entry's fixed-slot ArrayMesh surface, layout strides and CPU vertex/attribute mirrors.
func _sat_ensure_entry_surface(p_entry: Dictionary) -> void:
	if _terrain_enabled:
		_sat_ensure_terrain_entry_surface(p_entry)
		return
	# Preallocates one entry's persistent ArrayMesh surface (4 vertices per
	# fixed avatar slot, fixed index buffer, zero/degenerate initial data).
	# Region updates later mutate only changed 4-vertex slot ranges so the
	# engine-wide mesh surface cache generation (and GDR's persistent render
	# lists) are never invalidated by SAT rebuilds.
	var node := p_entry["node"] as MeshInstance3D
	var cap := int(p_entry["mesh_capacity"])
	var vertex_count := cap * 4
	var verts_init := PackedVector3Array()
	verts_init.resize(vertex_count)
	var uvs_init := PackedVector2Array()
	uvs_init.resize(vertex_count)
	var uv2s_init := PackedVector2Array()
	uv2s_init.resize(vertex_count)
	var indices := PackedInt32Array()
	indices.resize(cap * 6)
	for s in cap:
		var vbase := s * 4
		var ib := s * 6
		indices[ib] = vbase
		indices[ib + 1] = vbase + 2
		indices[ib + 2] = vbase + 1
		indices[ib + 3] = vbase
		indices[ib + 4] = vbase + 3
		indices[ib + 5] = vbase + 2
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts_init
	arrays[Mesh.ARRAY_TEX_UV] = uvs_init
	arrays[Mesh.ARRAY_TEX_UV2] = uv2s_init
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	node.mesh = mesh
	var fmt := mesh.surface_get_format(0)
	var v_stride := RenderingServer.mesh_surface_get_format_vertex_stride(fmt, vertex_count)
	var a_stride := RenderingServer.mesh_surface_get_format_attribute_stride(fmt, vertex_count)
	var v_off := RenderingServer.mesh_surface_get_format_offset(fmt, vertex_count, Mesh.ARRAY_VERTEX)
	var uv_off := RenderingServer.mesh_surface_get_format_offset(fmt, vertex_count, Mesh.ARRAY_TEX_UV)
	var uv2_off := RenderingServer.mesh_surface_get_format_offset(fmt, vertex_count, Mesh.ARRAY_TEX_UV2)
	var vfs := maxi(1, v_stride / 4)
	var afs := maxi(1, a_stride / 4)
	p_entry["surface_vertex_stride_f"] = vfs
	p_entry["surface_attr_stride_f"] = afs
	p_entry["surface_vertex_offset_f"] = v_off / 4
	p_entry["surface_uv_offset_f"] = uv_off / 4
	p_entry["surface_uv2_offset_f"] = uv2_off / 4
	var vf_init := PackedFloat32Array()
	vf_init.resize(vertex_count * vfs)
	var af_init := PackedFloat32Array()
	af_init.resize(vertex_count * afs)
	p_entry["surface_vf"] = vf_init
	p_entry["surface_af"] = af_init
	p_entry["surface_built"] = true


## Uploads merged contiguous dirty slot runs to an entry's mesh surface, falling back to a full upload when fragmented.
func _sat_upload_entry_slots(p_entry: Dictionary, p_slots: Array) -> void:
	# Uploads sorted dirty local slots as merged contiguous runs using region
	# buffer updates (byte offsets, not full-buffer uploads) unless the number
	# of fragmented runs exceeds SAT_FULL_UPLOAD_RUN_THRESHOLD, in which case
	# one full vertex/attribute upload is cheaper than many tiny RD updates.
	var vf: PackedFloat32Array = p_entry["surface_vf"]
	var af: PackedFloat32Array = p_entry["surface_af"]
	var vfs_i := int(p_entry["surface_vertex_stride_f"])
	var afs_i := int(p_entry["surface_attr_stride_f"])
	var mesh_update := (p_entry["node"] as MeshInstance3D).mesh as ArrayMesh
	var run_starts: Array = []
	var run_ends: Array = []
	var run_start := int(p_slots[0])
	var run_end := run_start
	for idx in range(1, p_slots.size()):
		var next_slot := int(p_slots[idx])
		if next_slot == run_end + 1:
			run_end = next_slot
		else:
			run_starts.append(run_start)
			run_ends.append(run_end)
			run_start = next_slot
			run_end = next_slot
	run_starts.append(run_start)
	run_ends.append(run_end)
	if run_starts.size() > SAT_FULL_UPLOAD_RUN_THRESHOLD:
		mesh_update.surface_update_vertex_region(0, 0, vf.to_byte_array())
		mesh_update.surface_update_attribute_region(0, 0, af.to_byte_array())
		_sat_upload_regions += 1
		return
	for r in run_starts.size():
		var rs := int(run_starts[r])
		var re := int(run_ends[r])
		var v0 := rs * 4 * vfs_i
		var v1 := (re + 1) * 4 * vfs_i
		var a0 := rs * 4 * afs_i
		var a1 := (re + 1) * 4 * afs_i
		mesh_update.surface_update_vertex_region(0, v0 * 4, vf.slice(v0, v1).to_byte_array())
		mesh_update.surface_update_attribute_region(0, a0 * 4, af.slice(a0, a1).to_byte_array())
		_sat_upload_regions += 1


## Clears and writes fixed-slot quads in one entry's CPU mirrors and uploads changed slot runs.
func _sat_apply_entry_slot_changes(p_entry: Dictionary, p_writes: Array, p_clears: Array) -> void:
	# Applies fixed-slot quad clears/writes to one entry's preallocated surface.
	# Avatar index i owns local slot i / _sat_model_slots in every entry of its
	# model slot, so an avatar leaving an entry clears that slot (degenerate
	# quad) and entering an entry writes the same slot there. The CPU mirrors
	# are updated in place and only changed slot runs are uploaded.
	if not bool(p_entry.get("surface_built", false)):
		_sat_ensure_entry_surface(p_entry)
	if _terrain_enabled:
		_sat_apply_terrain_entry_slot_changes(p_entry, p_writes, p_clears)
		return
	var vf: PackedFloat32Array = p_entry["surface_vf"]
	var af: PackedFloat32Array = p_entry["surface_af"]
	var vfs_i := int(p_entry["surface_vertex_stride_f"])
	var afs_i := int(p_entry["surface_attr_stride_f"])
	var voff_i := int(p_entry["surface_vertex_offset_f"])
	var uvoff_i := int(p_entry["surface_uv_offset_f"])
	var uv2off_i := int(p_entry["surface_uv2_offset_f"])
	for clear_variant in p_clears:
		var clear_slot := int(clear_variant)
		var cv0 := clear_slot * 4 * vfs_i
		var cv1 := cv0 + 4 * vfs_i
		for k in range(cv0, cv1):
			vf[k] = 0.0
		var ca0 := clear_slot * 4 * afs_i
		var ca1 := ca0 + 4 * afs_i
		for k in range(ca0, ca1):
			af[k] = 0.0
	var model_slot := int(p_entry["slot"])
	for write_variant in p_writes:
		var slot := int(write_variant)
		var idx := slot * _sat_model_slots + model_slot
		if idx < 0 or idx >= _avatars.size():
			continue
		var ax := _sat_avatar_ax[idx]
		var az := _sat_avatar_az[idx]
		var origin := _sat_avatar_origin[idx]
		var radius := _sat_avatar_radius[idx]
		var rect: Vector4 = _sat_avatar_rect[idx]
		var x0 := (rect.x * 2.0 - 1.0) * radius
		var x1 := ((rect.x + rect.z) * 2.0 - 1.0) * radius
		var z0 := (rect.y * 2.0 - 1.0) * radius
		var z1 := ((rect.y + rect.w) * 2.0 - 1.0) * radius
		var center := origin + ax * ((x0 + x1) * 0.5) + az * ((z0 + z1) * 0.5) + Vector3(0.0, 0.02, 0.0)
		var hx := ax * ((x1 - x0) * 0.5)
		var hz := az * ((z1 - z0) * 0.5)
		var p0 := center - hx - hz
		var p1 := center + hx - hz
		var p2 := center + hx + hz
		var p3 := center - hx + hz
		var vbase_v := slot * 4
		var vi0 := (vbase_v + 0) * vfs_i + voff_i
		vf[vi0] = p0.x
		vf[vi0 + 1] = p0.y
		vf[vi0 + 2] = p0.z
		var vi1 := (vbase_v + 1) * vfs_i + voff_i
		vf[vi1] = p1.x
		vf[vi1 + 1] = p1.y
		vf[vi1 + 2] = p1.z
		var vi2 := (vbase_v + 2) * vfs_i + voff_i
		vf[vi2] = p2.x
		vf[vi2 + 1] = p2.y
		vf[vi2 + 2] = p2.z
		var vi3 := (vbase_v + 3) * vfs_i + voff_i
		vf[vi3] = p3.x
		vf[vi3 + 1] = p3.y
		vf[vi3 + 2] = p3.z
		var phase := _sat_avatar_phase[idx]
		var rowf := float(_sat_avatar_row[idx])
		if _sat_rep != "bc4":
			rowf += float(maxi(_sat_avatar_tier[idx], 0)) * 256.0
		var ai0 := (vbase_v + 0) * afs_i
		af[ai0 + uvoff_i] = 0.0
		af[ai0 + uvoff_i + 1] = 0.0
		af[ai0 + uv2off_i] = phase
		af[ai0 + uv2off_i + 1] = rowf
		var ai1 := (vbase_v + 1) * afs_i
		af[ai1 + uvoff_i] = 1.0
		af[ai1 + uvoff_i + 1] = 0.0
		af[ai1 + uv2off_i] = phase
		af[ai1 + uv2off_i + 1] = rowf
		var ai2 := (vbase_v + 2) * afs_i
		af[ai2 + uvoff_i] = 1.0
		af[ai2 + uvoff_i + 1] = 1.0
		af[ai2 + uv2off_i] = phase
		af[ai2 + uv2off_i + 1] = rowf
		var ai3 := (vbase_v + 3) * afs_i
		af[ai3 + uvoff_i] = 0.0
		af[ai3 + uvoff_i + 1] = 1.0
		af[ai3 + uv2off_i] = phase
		af[ai3 + uv2off_i + 1] = rowf
	# Packed arrays are copy-on-write values in GDScript; write the mirrors
	# back so later incremental updates see prior slot changes.
	p_entry["surface_vf"] = vf
	p_entry["surface_af"] = af
	var changed_slots: Array = []
	changed_slots.append_array(p_writes)
	changed_slots.append_array(p_clears)
	if changed_slots.is_empty():
		return
	changed_slots.sort()
	_sat_changed_slots += changed_slots.size()
	_sat_upload_entry_slots(p_entry, changed_slots)


## Writes/clears terrain-mode slot state pixels and uploads the changed entry texture once.
func _sat_apply_terrain_entry_slot_changes(p_entry: Dictionary, p_writes: Array, p_clears: Array) -> void:
	var capacity := int(p_entry["mesh_capacity"])
	var image := p_entry["slot_state_image"] as Image
	if image == null:
		return
	for clear_variant in p_clears:
		var clear_slot := int(clear_variant)
		if clear_slot < 0 or clear_slot >= capacity:
			continue
		image.set_pixel(clear_slot, 0, Color(0.0, 0.0, 0.0, 0.0))
		image.set_pixel(clear_slot, 1, Color(0.0, 0.0, 0.0, 0.0))
	var model_slot := int(p_entry["slot"])
	for write_variant in p_writes:
		var slot := int(write_variant)
		if slot < 0 or slot >= capacity:
			continue
		var idx := slot * _sat_model_slots + model_slot
		if idx < 0 or idx >= _avatars.size():
			continue
		var ax := _sat_avatar_ax[idx]
		var az := _sat_avatar_az[idx]
		var origin := _sat_avatar_origin[idx]
		var radius := _sat_avatar_radius[idx]
		var rect: Vector4 = _sat_avatar_rect[idx]
		var x0 := (rect.x * 2.0 - 1.0) * radius
		var x1 := ((rect.x + rect.z) * 2.0 - 1.0) * radius
		var z0 := (rect.y * 2.0 - 1.0) * radius
		var z1 := ((rect.y + rect.w) * 2.0 - 1.0) * radius
		var mid_x := (x0 + x1) * 0.5
		var mid_z := (z0 + z1) * 0.5
		var center_x := origin.x + ax.x * mid_x + az.x * mid_z
		var center_z := origin.z + ax.z * mid_x + az.z * mid_z
		var half_x := (x1 - x0) * 0.5
		var half_z := (z1 - z0) * 0.5
		var phase := _sat_avatar_phase[idx]
		var rowf := float(_sat_avatar_row[idx])
		if _sat_rep != "bc4":
			rowf += float(maxi(_sat_avatar_tier[idx], 0)) * 256.0
		image.set_pixel(slot, 0, Color(center_x, center_z, ax.x * half_x, ax.z * half_x))
		image.set_pixel(slot, 1, Color(az.x * half_z, az.z * half_z, phase, rowf))
	if p_writes.is_empty() and p_clears.is_empty():
		return
	_sat_changed_slots += p_writes.size() + p_clears.size()
	var texture = p_entry.get("slot_state_texture")
	if texture != null:
		(texture as ImageTexture).update(image)
		_sat_upload_regions += 1


## Rebuilds SAT classification/entry assignments and incrementally updates only changed fixed avatar slots.
func _sat_rebuild(p_initial: bool, p_light_dir: Vector3, p_light_changed: bool = true, p_preclassified: bool = false, p_transforms_changed: bool = false, p_tiers: PackedInt32Array = PackedInt32Array()) -> bool:
	# Rebuilds SAT classification (or reuses cached rows when light/transforms
	# did not change) and then only the fixed avatar slots whose entry,
	# light-dependent row/radius/rect, or transform changed. Textures,
	# materials and nodes are created lazily once and reused across later
	# light/camera rebuilds. p_tiers holds a batch-resolved level per avatar
	# when the caller already ran it; otherwise it is batch-resolved here.
	# p_transforms_changed forces every active atlas avatar's quad dirty because
	# its world axes/origin may have rotated even when the baked row stayed the
	# same.
	var t0 := Time.get_ticks_usec()
	_sat_light_dir = p_light_dir
	_sat_last_rebuild_had_transforms = p_transforms_changed
	var n := _avatars.size()
	var old_entry := _sat_avatar_entry.duplicate()
	if old_entry.size() != n:
		old_entry.resize(n)
		old_entry.fill(-1)
	_sat_avatar_entry.resize(n)
	_sat_avatar_row.resize(n)
	_sat_avatar_radius.resize(n)
	_sat_avatar_rect.resize(n)
	_sat_avatar_tier.resize(n)
	_sat_avatar_real_state.resize(n)

	# Apply cached scan rows or classify directly; camera-only LOD rebuilds
	# keep their cached rows/radius/rects.
	var avatar_light_changed := PackedByteArray()
	avatar_light_changed.resize(n)
	if p_light_changed:
		if p_preclassified and _sat_scan_row.size() == n:
			for i in n:
				var new_row := _sat_scan_row[i]
				var new_radius := _sat_scan_radius[i]
				var new_rect: Vector4 = _sat_scan_rect[i]
				var changed := p_initial or new_row != _sat_avatar_row[i] or absf(new_radius - _sat_avatar_radius[i]) > 0.0001 or _sat_rect_differs(new_rect, _sat_avatar_rect[i])
				if changed:
					avatar_light_changed[i] = 1
				_sat_avatar_row[i] = new_row
				_sat_avatar_radius[i] = new_radius
				_sat_avatar_rect[i] = new_rect
		else:
			for i in n:
				var slot_i := i % _sat_model_slots
				var meta: Dictionary = (_sat_defs[slot_i * _sat_lod_count] as Dictionary)["meta"]
				var cls := _sat_classify(_sat_avatar_inv_basis[i], meta, p_light_dir)
				var new_row := int(cls.x)
				var new_radius := cls.y
				var new_rect := _sat_rect_for(meta, new_row, meta.has("rects"))
				if p_initial or new_row != _sat_avatar_row[i] or absf(new_radius - _sat_avatar_radius[i]) > 0.0001 or _sat_rect_differs(new_rect, _sat_avatar_rect[i]):
					avatar_light_changed[i] = 1
				_sat_avatar_row[i] = new_row
				_sat_avatar_radius[i] = new_radius
				_sat_avatar_rect[i] = new_rect

	# Resolve per-avatar shadow LOD levels (preclassified by the scan when
	# available), assign entries and collect fixed-slot clear/write operations.
	var cam_pos_tier := _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	var tiers: PackedInt32Array
	if p_tiers.size() == n:
		tiers = p_tiers
	else:
		tiers = _sat_resolve_tiers_batch(cam_pos_tier)
	var counts: Array[int] = []
	counts.resize(_sat_defs.size())
	counts.fill(0)
	var dirty := PackedByteArray()
	dirty.resize(_sat_defs.size())
	dirty.fill(0)
	var clear_by_entry: Array = []
	var write_by_entry: Array = []
	clear_by_entry.resize(_sat_defs.size())
	write_by_entry.resize(_sat_defs.size())
	for e in _sat_defs.size():
		clear_by_entry[e] = []
		write_by_entry[e] = []
	var real_count := 0
	var tier_counts := PackedInt32Array()
	tier_counts.resize(_sat_tier_count)
	tier_counts.fill(0)
	var toggle_usec := 0
	var assign_t0 := Time.get_ticks_usec()
	for i in n:
		var local_slot := i / _sat_model_slots
		if _sat_limit >= 0 and i >= _sat_limit:
			_sat_avatar_entry[i] = -1
			_sat_avatar_tier[i] = -1
			var prev_limited := old_entry[i]
			if prev_limited >= 0:
				(clear_by_entry[prev_limited] as Array).append(local_slot)
				dirty[prev_limited] = 1
			continue
		var slot := i % _sat_model_slots
		var tier := int(tiers[i]) if i < tiers.size() else 0
		_sat_avatar_tier[i] = tier
		if tier >= 0 and tier < tier_counts.size():
			tier_counts[tier] = tier_counts[tier] + 1
		var atlas_lod := int(_sat_atlas_map[tier]) if tier >= 0 and tier < _sat_atlas_map.size() else -1
		var entry_id := -1
		var wants_real_shadow := atlas_lod < 0
		if wants_real_shadow:
			real_count += 1
		else:
			entry_id = slot * _sat_lod_count + atlas_lod
		var desired_real := 1 if wants_real_shadow else 0
		if _sat_avatar_real_state[i] != desired_real:
			var toggle_t0 := Time.get_ticks_usec()
			_sat_apply_avatar_real_state(i, wants_real_shadow)
			toggle_usec += Time.get_ticks_usec() - toggle_t0
		var prev: int = old_entry[i]
		_sat_avatar_entry[i] = entry_id
		if entry_id >= 0:
			counts[entry_id] = counts[entry_id] + 1
		if prev != entry_id:
			if prev >= 0:
				(clear_by_entry[prev] as Array).append(local_slot)
				dirty[prev] = 1
			if entry_id >= 0:
				(write_by_entry[entry_id] as Array).append(local_slot)
				dirty[entry_id] = 1
		elif entry_id >= 0 and p_light_changed and (avatar_light_changed[i] != 0 or p_transforms_changed):
			(write_by_entry[entry_id] as Array).append(local_slot)
			dirty[entry_id] = 1
	_sat_real_count = real_count
	_sat_tier_counts = tier_counts
	_sat_config_dirty = false
	_sat_last_toggle_ms = float(toggle_usec) / 1000.0
	_sat_last_assign_ms = float(Time.get_ticks_usec() - assign_t0) / 1000.0

	# Ensure texture/material/node exist and apply only changed fixed slots.
	_sat_entry_counts = counts
	if not _sat_apply_entry_updates(write_by_entry, clear_by_entry, _sat_entry_counts, dirty):
		return false
	_sat_finish_rebuild(p_initial, p_light_dir, dirty, t0)
	return true


## Ensures used entries are ready, applies slot clears/writes, hides empty entries and refreshes the active entry list.
func _sat_apply_entry_updates(p_write_by_entry: Array, p_clear_by_entry: Array, p_counts: Array[int], p_dirty: PackedByteArray) -> bool:
	# Shared surface phase for full and incremental rebuilds: ensures used
	# entries are ready, applies fixed-slot clears/writes, hides empty entries
	# and refreshes the active entry list/count summary. Records surface_ms.
	# Returns false if a required atlas texture/material could not be created.
	var surface_t0 := Time.get_ticks_usec()
	_sat_changed_slots = 0
	_sat_upload_regions = 0
	_sat_entries.clear()
	_sat_entries.resize(_sat_defs.size())
	var used_summary := ""
	for entry_id in _sat_defs.size():
		var entry: Dictionary = _sat_defs[entry_id]
		var count := p_counts[entry_id]
		var writes: Array = p_write_by_entry[entry_id]
		var clears: Array = p_clear_by_entry[entry_id]
		if count <= 0:
			var hidden_node = entry.get("node")
			if hidden_node != null:
				(hidden_node as MeshInstance3D).visible = false
			if not clears.is_empty() and bool(entry.get("surface_built", false)):
				_sat_apply_entry_slot_changes(entry, [], clears)
			_sat_entries[entry_id] = {}
			continue
		if not _sat_ensure_entry_ready(entry_id):
			return false
		if not bool(entry.get("surface_built", false)) or not writes.is_empty() or not clears.is_empty():
			_sat_apply_entry_slot_changes(entry, writes, clears)
		var node := entry["node"] as MeshInstance3D
		node.visible = _sat_draw
		used_summary += "lod%d:%d " % [int(entry["lod"]), count]
		_sat_entries[entry_id] = { "entry": entry, "mat": entry["mat"], "node": node }
	_sat_used_summary = used_summary
	_sat_last_surface_ms = float(Time.get_ticks_usec() - surface_t0) / 1000.0
	return true


## Records rebuild timestamps/flags and emits the throttled SAT rebuild and rotation diagnostics.
func _sat_finish_rebuild(p_initial: bool, p_light_dir: Vector3, p_dirty: PackedByteArray, p_t0: int) -> void:
	# Common rebuild completion: timestamps, pending flags, rotation log and
	# throttled ANIM_BENCH_SAT_REBUILD timing summary.
	_sat_rebuild_count += 1
	var now_usec := Time.get_ticks_usec()
	_sat_last_rebuild_ms = float(now_usec - p_t0) / 1000.0
	_sat_last_rebuild_usec = now_usec
	_sat_last_cam_pos = _flyby_camera.global_position if _flyby_camera != null else Vector3.ZERO
	_sat_pending_camera_rebuild = false
	_sat_pending_transform_scan = false
	var n := _avatars.size()
	if n > 0 and (_avatar_yaw_deg != 0.0 or _avatar_yaw_step_deg != 0.0 or _avatar_spin_deg_s != 0.0 or _move):
		var row0 := _sat_avatar_row[0]
		var entry0 := _sat_avatar_entry[0]
		if p_initial or row0 != _sat_last_rotate_log_row or entry0 != _sat_last_rotate_log_entry:
			_sat_last_rotate_log_row = row0
			_sat_last_rotate_log_entry = entry0
			var gt0 := _avatars[0].global_transform
			var local_dir0 := (gt0.basis.inverse() * p_light_dir).normalized()
			var meta0: Dictionary = (_sat_defs[0] as Dictionary)["meta"]
			var orientations0 := int(meta0["orientations"])
			var ori0 := posmod(row0, orientations0)
			print("ANIM_BENCH_SAT_ROTATE avatar=0 yaw_deg=%.2f local_light=(%.3f,%.3f,%.3f) row=%d ori=%d/%d entry=%d tier=%d transforms_changed=%d" % [
				rad_to_deg(_avatars[0].rotation.y), local_dir0.x, local_dir0.y, local_dir0.z,
				row0, ori0, orientations0, entry0, _sat_avatar_tier[0], 1 if _sat_last_rebuild_had_transforms else 0,
			])
	if p_initial or now_usec - _sat_last_rebuild_log_usec >= 1000000:
		_sat_last_rebuild_log_usec = now_usec
		var elev_deg := rad_to_deg(asin(clampf(-p_light_dir.y, -1.0, 1.0)))
		var az_deg := fposmod(rad_to_deg(atan2(p_light_dir.x, p_light_dir.z)), 360.0)
		var tier_parts: Array[String] = []
		for t in _sat_tier_counts.size():
			tier_parts.append("L%d:%s=%d" % [t, _sat_level_label(t), _sat_tier_counts[t]])
		print("ANIM_BENCH_SAT_REBUILD initial=%d rebuilds=%d scans=%d light_dir=(%.3f,%.3f,%.3f) sun_azimuth_deg=%.2f sun_elevation_deg=%.2f avatars=%d atlas_mb=%.1f used=[%s] rebuild_ms=%.2f scan_ms=%.2f resolve_ms=%.2f assign_ms=%.2f surface_ms=%.2f toggle_ms=%.2f changed_slots=%d upload_regions=%d dirty_entries=%d map=%s bounds=%s tier_counts=[%s] tint=%d real=%d toggles=%d" % [
			int(p_initial), _sat_rebuild_count, _sat_scan_count, p_light_dir.x, p_light_dir.y, p_light_dir.z, az_deg, elev_deg,
			n, float(_sat_loaded_atlas_bytes) / (1024.0 * 1024.0), _sat_used_summary.strip_edges(), _sat_last_rebuild_ms,
			_sat_last_scan_ms, _sat_last_resolve_ms, _sat_last_assign_ms, _sat_last_surface_ms, _sat_last_toggle_ms,
			_sat_changed_slots, _sat_upload_regions,
			_dirty_count(p_dirty), _sat_map_csv(), _sat_bounds_csv(), " ".join(tier_parts), 1 if _sat_tint_enabled else 0, _sat_real_count, _sat_shadow_toggle_count,
		])


## Fast LOD-only rebuild that reassigns only avatars whose shadow tier changed.
func _sat_rebuild_tier_changes(p_light_dir: Vector3, p_tiers: PackedInt32Array, p_changed_indices: PackedInt32Array) -> bool:
	# Fast camera/config LOD rebuild: only avatars whose tier changed are
	# reassigned. Row/radius/rect and transforms are unchanged on this path, so
	# unchanged avatars cost nothing even at 10K. Entry counts and tier counts
	# are maintained persistently for incremental updates.
	var t0 := Time.get_ticks_usec()
	_sat_last_rebuild_had_transforms = false
	var n := _avatars.size()
	var dirty := PackedByteArray()
	dirty.resize(_sat_defs.size())
	dirty.fill(0)
	var clear_by_entry: Array = []
	var write_by_entry: Array = []
	clear_by_entry.resize(_sat_defs.size())
	write_by_entry.resize(_sat_defs.size())
	for e in _sat_defs.size():
		clear_by_entry[e] = []
		write_by_entry[e] = []
	var toggle_usec := 0
	var assign_t0 := Time.get_ticks_usec()
	for ci_variant in p_changed_indices:
		var i := int(ci_variant)
		if i < 0 or i >= n:
			continue
		var new_tier := int(p_tiers[i]) if i < p_tiers.size() else 0
		var old_tier := _sat_avatar_tier[i]
		if new_tier == old_tier:
			continue
		if old_tier >= 0 and old_tier < _sat_tier_counts.size():
			_sat_tier_counts[old_tier] = _sat_tier_counts[old_tier] - 1
		if new_tier >= 0 and new_tier < _sat_tier_counts.size():
			_sat_tier_counts[new_tier] = _sat_tier_counts[new_tier] + 1
		_sat_avatar_tier[i] = new_tier
		var slot := i % _sat_model_slots
		var local_slot := i / _sat_model_slots
		var atlas_lod := int(_sat_atlas_map[new_tier]) if new_tier >= 0 and new_tier < _sat_atlas_map.size() else -1
		var wants_real_shadow := atlas_lod < 0
		var new_entry := -1
		if not wants_real_shadow:
			new_entry = slot * _sat_lod_count + atlas_lod
		var desired_real := 1 if wants_real_shadow else 0
		if _sat_avatar_real_state[i] != desired_real:
			var old_real_shadow := _sat_avatar_real_state[i] == 1
			if old_real_shadow != wants_real_shadow:
				_sat_real_count += 1 if wants_real_shadow else -1
			var toggle_t0 := Time.get_ticks_usec()
			_sat_apply_avatar_real_state(i, wants_real_shadow)
			toggle_usec += Time.get_ticks_usec() - toggle_t0
		var old_entry := _sat_avatar_entry[i]
		if new_entry != old_entry:
			if old_entry >= 0:
				(clear_by_entry[old_entry] as Array).append(local_slot)
				_sat_entry_counts[old_entry] = _sat_entry_counts[old_entry] - 1
				dirty[old_entry] = 1
			if new_entry >= 0:
				(write_by_entry[new_entry] as Array).append(local_slot)
				_sat_entry_counts[new_entry] = _sat_entry_counts[new_entry] + 1
				dirty[new_entry] = 1
			_sat_avatar_entry[i] = new_entry
	_sat_last_toggle_ms = float(toggle_usec) / 1000.0
	_sat_last_assign_ms = float(Time.get_ticks_usec() - assign_t0) / 1000.0
	_sat_config_dirty = false
	if not _sat_apply_entry_updates(write_by_entry, clear_by_entry, _sat_entry_counts, dirty):
		return false
	_sat_finish_rebuild(false, p_light_dir, dirty, t0)
	return true


## Returns the number of entries marked dirty in a rebuild dirty map.
func _dirty_count(p_dirty: PackedByteArray) -> int:
	# Counts entries marked dirty in this rebuild (diagnostic only; avoids the
	# log line overflowing with per-entry flags).
	var total := 0
	for v in p_dirty:
		total += int(v)
	return total


## Scans sun, transform, camera and config changes and triggers a full or tier-only SAT rebuild when needed.
func _sat_maybe_rebuild() -> void:
	# Rebuilds only when a sun-direction, avatar-transform, or camera-LOD
	# change actually alters some avatar's tile row/rect/radius/LOD or quad
	# axes. Sub-orientation sun drift and tiny rotations keep the baked quads
	# valid and cost nothing. Camera-LOD and throttled rebuilds are deferred
	# across scans and retried until applied.
	if _flyby_camera == null:
		return
	var dir := _sat_sun_light_dir()
	var light_moved := dir.dot(_sat_light_dir) < 1.0 - 0.0000001
	var cam_pos := _flyby_camera.global_position
	var cam_moved := _sat_tier_count > 1 and cam_pos.distance_squared_to(_sat_last_cam_pos) > 1e-10
	var config_dirty := _sat_config_dirty
	var transforms_may_change := _move or absf(_avatar_spin_deg_s) > 0.0001
	var pending_transform := _sat_pending_transform_scan
	if not light_moved and not cam_moved and not _sat_pending_camera_rebuild and not config_dirty and not transforms_may_change and not pending_transform:
		return
	var now_usec := Time.get_ticks_usec()
	var n := _avatars.size()
	var scan_interval_usec := 0
	if n > 4096:
		scan_interval_usec = 250000
	elif n > 256:
		scan_interval_usec = 50000
	if scan_interval_usec > 0 and now_usec - _sat_last_scan_usec < scan_interval_usec:
		return
	_sat_last_scan_usec = now_usec
	_sat_scan_count += 1
	var scan_t0 := Time.get_ticks_usec()
	var transforms_changed := false
	if transforms_may_change or pending_transform:
		transforms_changed = _sat_refresh_avatar_transforms()
	var geometry_inputs_changed := light_moved or transforms_changed or pending_transform
	var need_rebuild := false
	var geometry_for_rebuild := false
	if geometry_inputs_changed:
		_sat_scan_row.resize(n)
		_sat_scan_radius.resize(n)
		_sat_scan_rect.resize(n)
		var transform_quad_dirty := transforms_changed or pending_transform
		for i in n:
			var slot_i := i % _sat_model_slots
			var meta: Dictionary = (_sat_defs[slot_i * _sat_lod_count] as Dictionary)["meta"]
			var cls := _sat_classify(_sat_avatar_inv_basis[i], meta, dir)
			var row := int(cls.x)
			var rect := _sat_rect_for(meta, row, meta.has("rects"))
			_sat_scan_row[i] = row
			_sat_scan_radius[i] = cls.y
			_sat_scan_rect[i] = rect
			if _sat_limit >= 0 and i >= _sat_limit:
				continue
			# Real-shadow tiers follow the engine light/transform without SAT
			# geometry; only atlas-tier avatars need a quad rebuild. Their cached
			# row/radius/rect is still refreshed below for a later move into an
			# atlas tier. Transform changes dirty the quad even if the baked row
			# is unchanged because its world axes/origin changed.
			if not need_rebuild and _sat_avatar_entry[i] >= 0 and (transform_quad_dirty or row != _sat_avatar_row[i] or absf(cls.y - _sat_avatar_radius[i]) > 0.0001 or _sat_rect_differs(rect, _sat_avatar_rect[i])):
				need_rebuild = true
		if need_rebuild:
			geometry_for_rebuild = true
		else:
			for i in n:
				_sat_avatar_row[i] = _sat_scan_row[i]
				_sat_avatar_radius[i] = _sat_scan_radius[i]
				_sat_avatar_rect[i] = _sat_scan_rect[i]
			_sat_pending_transform_scan = false
			pending_transform = false
	var tiers := PackedInt32Array()
	var tiers_resolved := false
	var changed_tiers := PackedInt32Array()
	if not need_rebuild and (cam_moved or _sat_pending_camera_rebuild or config_dirty or transforms_changed or pending_transform):
		tiers = _sat_resolve_tiers_batch(cam_pos)
		tiers_resolved = true
		for i in n:
			if _sat_limit >= 0 and i >= _sat_limit:
				continue
			if int(tiers[i]) != _sat_avatar_tier[i]:
				changed_tiers.append(i)
		if changed_tiers.size() > 0:
			need_rebuild = true
	if not need_rebuild:
		_sat_light_dir = dir
		_sat_last_cam_pos = cam_pos
		_sat_pending_camera_rebuild = false
		_sat_pending_transform_scan = false
		_sat_config_dirty = false
		_sat_last_scan_ms = float(Time.get_ticks_usec() - scan_t0) / 1000.0
		return
	if geometry_for_rebuild:
		_sat_pending_transform_scan = true
	if not tiers_resolved:
		tiers = _sat_resolve_tiers_batch(cam_pos)
	_sat_last_scan_ms = float(Time.get_ticks_usec() - scan_t0) / 1000.0
	var rebuild_interval_usec := 0
	if n > 4096:
		rebuild_interval_usec = 500000
	elif n > 1024:
		rebuild_interval_usec = 150000
	if rebuild_interval_usec > 0 and now_usec - _sat_last_rebuild_usec < rebuild_interval_usec:
		if not geometry_for_rebuild and (cam_moved or _sat_pending_camera_rebuild or config_dirty):
			_sat_pending_camera_rebuild = true
		return
	if geometry_for_rebuild:
		_sat_rebuild(false, dir, true, true, transforms_changed or pending_transform, tiers)
	else:
		_sat_rebuild_tier_changes(dir, tiers, changed_tiers)


## Polls SAT preload/prewarm, updates shader phase offsets and triggers SAT rebuild checks.
func _sat_update(p_dt: float) -> void:
	if not _sat:
		return
	_sat_poll_stream_preload()
	_sat_poll_prewarm()
	if not _sat:
		return
	if _sat_freeze:
		return
	# Follow the real AnimationPlayer timeline rather than a separate wall-clock
	# timer: a private timer started at a constant offset from the mesh animation
	# (first-frame / setup delta) and jittered relative to engine delta.
	var shared_offset := false
	var offset := 0.0
	if not _animate:
		shared_offset = true
	elif _sat_ref_player != null and _sat_ref_player.current_animation_length > 0.0:
		var ref_phase := fposmod(_sat_ref_player.current_animation_position / _sat_ref_player.current_animation_length, 1.0)
		offset = fposmod(ref_phase - _sat_ref_phase0, 1.0)
		shared_offset = true
	if shared_offset:
		_sat_current_phase_offset = offset
		if absf(offset - _sat_applied_phase_offset) > 0.0000001:
			_sat_applied_phase_offset = offset
			for ent in _sat_entries:
				if ent.is_empty():
					continue
				(ent["mat"] as ShaderMaterial).set_shader_parameter("sat_phase_offset", offset)
	else:
		_sat_current_phase_offset = 0.0
		_sat_clock += p_dt
		for ent in _sat_entries:
			if ent.is_empty():
				continue
			var meta: Dictionary = (ent["entry"] as Dictionary)["meta"]
			var dur := maxf(float(meta["duration"]), 0.001)
			(ent["mat"] as ShaderMaterial).set_shader_parameter("sat_phase_offset", fposmod(_sat_clock / dur, 1.0))
	_sat_maybe_rebuild()
