## Goddem Bone VAT Milestone 5 phase-quantisation validation harness.
##
## Uses the Milestone 3 shared-pose crowd path (same compute/skin shaders and
## persistent palette) with continuous per-character animation phases.
## Characters are grouped by skeleton reference-pose identity, clip, effective
## time tick, playback speed, blend state and procedural flag. Phase
## quantisation maps each looping clip's effective phase to the nearest of a
## configurable number of buckets (phase = bucket / bucket_count) before the
## pose key and compute pose are built; `--buckets=0` keeps exact time.
##
## For every sample the harness runs an exact-time pass and a quantised pass
## over the same crowd state, then reports unique-pose reduction, CPU grouping
## and assignment timings, per-character phase error, exact-vs-quantised GPU
## palette matrix error, rendered silhouette IoU/mask differences and bucket
## usage. No engine C++ or production animation/render defaults are touched.
##
## Run (native Vulkan, via gpu-lock):
##   godot --path W:\Work\Godot\animation-bench-webgpu res://bonevat/bonevat_phase.tscn \
##     --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 \
##     --disable-vsync -- --scenario=B --count=100 --buckets=16 --samples=3 \
##     --shot_dir=W:\temp\bonevat_m5_b_100_16
##
## Options:
##   --scenario=A|B|C|D   A=single clip continuous phases, B=3 clips continuous
##                        phases, C=single shared phase, D=mixed models/materials
##                        with continuous phases per skeleton
##   --count=N            Crowd size (default 100)
##   --buckets=N          Phase buckets; 0 = exact time (default 16)
##   --samples=N          Validation sample steps (default 3)
##   --shot_dir=PATH      Output directory for PNG/report JSON
##   --asset_dir=DIR      res:// directory with Milestone 1 baked assets
extends Node3D

const DEFAULT_SCENARIO := "B"
const DEFAULT_COUNT := 100
const DEFAULT_BUCKETS := 16
const DEFAULT_SAMPLES := 3
const ASSET_DIR := "res://bonevat"
const SHOT_DIR := "W:/temp/bonevat_m5"
const COMPUTE_SHADER_PATH := "res://bonevat/bonevat_crowd_compute.glsl"
const SKIN_SHADER_PATH := "res://bonevat/bonevat_crowd_skin.gdshader"
const GRID_SPACING := 1.25
const BACKGROUND_COLOR := Color(0.035, 0.05, 0.08, 1.0)
const FOREGROUND_THRESHOLD := 6
const PIXEL_DIFF_REPORT_THRESHOLD := 16
const MODEL_DEFS := [
	{"name": "human-priest", "skeleton": "human-priest_all.skeleton.json", "glb": "res://assets/avatars/human-priest.glb"},
	{"name": "dwarf-knight", "skeleton": "dwarf-knight.skeleton.json", "glb": "res://assets/avatars/dwarf-knight.glb"},
	{"name": "human-pose-variant", "skeleton": "", "glb": "res://assets/avatars/human-priest.glb"},
	{"name": "elf-hunter", "skeleton": "elf-hunter.skeleton.json", "glb": "res://assets/avatars/elf-hunter.glb"},
]
const MATERIAL_TINTS := [
	Color(0.86, 0.86, 0.86),
	Color(0.86, 0.42, 0.32),
	Color(0.32, 0.56, 0.9),
	Color(0.42, 0.82, 0.45),
]

var _scenario := DEFAULT_SCENARIO
var _count := DEFAULT_COUNT
var _phase_buckets := DEFAULT_BUCKETS
var _sample_count := DEFAULT_SAMPLES
var _shot_dir := SHOT_DIR
var _asset_dir := ASSET_DIR
var _failed := false

var _rd: RenderingDevice
var _compute_shader: RID
var _compute_pipeline: RID
var _uniform_set: RID
var _sampler: RID
var _anim_texture: RID
var _palette_texture: RID
var _palette_view: Texture2DRD
var _skeleton_info_buffer: RID
var _skeleton_ref_buffer: RID
var _parents_buffer: RID
var _inverse_bind_buffer: RID
var _clips_buffer: RID
var _poses_buffer: RID
var _skin_shader: Shader
var _materials: Array[ShaderMaterial] = []

var _animation_meta: Dictionary = {}
var _clip_meta_by_index: Array[Dictionary] = []
var _clip_indices: Array[int] = []
var _clip_name_to_index := {}
var _anim_image_data: PackedByteArray
var _sample_rate := 30.0
var _bone_count := 0
var _max_bone_count := 0
var _palette_width := 0
var _pose_capacity := 1
var _pose_bytes := PackedByteArray()
var _skeleton_setups: Array[Dictionary] = []
var _scenes_cache := {}
var _characters: Array[Dictionary] = []
var _pose_key_to_id := {}
var _pose_share_counts := PackedInt32Array()
var _pose_skeletons := PackedInt32Array()
var _assigned_pose_ids := PackedInt32Array()
var _pose_bytes_used := 0
var _frame_index := 0

var _grid_cols := 8
var _grid_rows := 8
var _grid_max_dim := 10.0


## Entry point: parse options, build the scene/RD pipeline/crowd and run validation.
func _ready() -> void:
	_parse_options()
	_compute_grid()
	_setup_environment()
	if not _load_assets():
		_fail("failed to load Bone VAT assets")
		return
	if not _setup_rendering_device():
		return
	if not _setup_materials():
		return
	if not _setup_characters():
		return
	_run_validation.call_deferred()


## Parses supported `--key=value` user arguments.
func _parse_options() -> void:
	for arg in OS.get_cmdline_user_args():
		if not arg.begins_with("--") or not arg.contains("="):
			continue
		var pair := arg.substr(2).split("=", true, 1)
		var key := pair[0]
		var value := pair[1]
		match key:
			"scenario":
				_scenario = value.to_upper()
			"count":
				_count = maxi(1, int(value))
			"buckets":
				_phase_buckets = maxi(0, int(value))
			"samples":
				_sample_count = maxi(1, int(value))
			"shot_dir":
				_shot_dir = value
			"asset_dir":
				_asset_dir = value
	if _scenario not in ["A", "B", "C", "D"]:
		_fail("unsupported scenario '%s' (use A/B/C/D)" % _scenario)
	if _phase_buckets > 4096:
		_fail("unsupported phase bucket count %d (use 0 for exact or 1..4096)" % _phase_buckets)


## Computes grid dimensions and extent for the configured crowd size.
func _compute_grid() -> void:
	_grid_cols = int(ceil(sqrt(float(_count))))
	_grid_rows = int(ceil(float(_count) / float(_grid_cols)))
	_grid_max_dim = maxf(float(_grid_cols), float(_grid_rows)) * GRID_SPACING


## Builds the camera, background environment and ground plane for the crowd.
func _setup_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = BACKGROUND_COLOR
	world_env.environment = env
	add_child(world_env)

	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(_grid_max_dim * 2.2, _grid_max_dim * 2.2)
	ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	ground_material.albedo_color = Color(0.08, 0.1, 0.13)
	ground.material_override = ground_material
	ground.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(ground)

	var camera := Camera3D.new()
	camera.fov = 42.0
	add_child(camera)
	var cam_height := maxf(3.5, _grid_max_dim * 0.62 + 1.0)
	var cam_distance := maxf(4.5, _grid_max_dim * 0.95 + 1.5)
	camera.look_at_from_position(Vector3(0.0, cam_height, cam_distance), Vector3(0.0, 0.9, 0.0), Vector3.UP)
	camera.current = true


## Loads animation metadata, clip list, DDS payload and all skeleton setups.
func _load_assets() -> bool:
	var meta_path := _asset_dir.path_join("human-priest_all.bvat.json")
	if not FileAccess.file_exists(meta_path):
		push_error("missing Bone VAT metadata: %s" % meta_path)
		return false
	var parsed_meta = JSON.parse_string(FileAccess.get_file_as_string(meta_path))
	if not (parsed_meta is Dictionary):
		push_error("invalid Bone VAT animation metadata")
		return false
	_animation_meta = parsed_meta
	_sample_rate = float(_animation_meta.get("sample_rate", 30.0))
	var clips: Array = _animation_meta.get("clips", [])
	for i in clips.size():
		var clip: Dictionary = clips[i]
		_clip_meta_by_index.append(clip)
		var clip_name := str(clip.get("name", ""))
		_clip_name_to_index[clip_name] = i
		if clip_name in ["Idle", "Walk", "Run"]:
			_clip_indices.append(i)
	if _clip_indices.is_empty():
		for i in clips.size():
			_clip_indices.append(i)
	if _clip_indices.is_empty():
		push_error("Bone VAT asset has no clips")
		return false
	var dds_path := _asset_dir.path_join(str(_animation_meta.get("texture", "")))
	if not FileAccess.file_exists(dds_path):
		push_error("missing Bone VAT DDS: %s" % dds_path)
		return false
	var image := Image.new()
	var err := image.load_dds_from_buffer(FileAccess.get_file_as_bytes(dds_path))
	if err != OK or image.get_format() != Image.FORMAT_RGBAH:
		push_error("failed to load Bone VAT RGBA16F DDS: %s" % error_string(err))
		return false
	_anim_image_data = image.get_data()
	var expected_signature := str(_animation_meta.get("skeleton_signature", ""))
	for def in MODEL_DEFS:
		if str(def["skeleton"]) == "":
			continue
		var setup := _load_skeleton_setup(_asset_dir.path_join(str(def["skeleton"])), str(def["name"]))
		if setup.is_empty():
			return false
		if str(setup["signature"]) != expected_signature:
			push_error("skeleton signature mismatch for %s" % str(def["name"]))
			return false
		_skeleton_setups.append(setup)
	# Model C is a synthetic compatible reference-pose variant of human-priest
	# (rotated LeftArm rest + shifted Hips rest, inverse binds recomputed).
	var variant := _make_pose_variant_setup(_skeleton_setups[0], str(MODEL_DEFS[2]["name"]))
	if variant.is_empty():
		return false
	_skeleton_setups.insert(2, variant)
	_bone_count = int(_skeleton_setups[0]["bone_count"])
	_max_bone_count = 0
	for setup in _skeleton_setups:
		_max_bone_count = maxi(_max_bone_count, int(setup["bone_count"]))
	if _max_bone_count <= 0 or _max_bone_count > 64:
		push_error("unsupported Bone VAT bone count %d" % _max_bone_count)
		return false
	_palette_width = _max_bone_count * 3
	_pose_capacity = maxi(_count, 16)
	_pose_bytes.resize(_pose_capacity * 16)
	_pose_share_counts.resize(_pose_capacity)
	_pose_skeletons.resize(_pose_capacity)
	_assigned_pose_ids.resize(_count)
	_assigned_pose_ids.fill(-1)
	return true


## Loads one skeleton asset JSON into a setup dictionary with packed arrays.
func _load_skeleton_setup(p_path: String, p_id: String) -> Dictionary:
	if not FileAccess.file_exists(p_path):
		push_error("missing skeleton asset: %s" % p_path)
		return {}
	var parsed = JSON.parse_string(FileAccess.get_file_as_string(p_path))
	if not (parsed is Dictionary):
		push_error("invalid skeleton JSON: %s" % p_path)
		return {}
	var meta := parsed as Dictionary
	var bones: Array = meta.get("bones", [])
	var count := bones.size()
	if count <= 0:
		push_error("empty skeleton: %s" % p_path)
		return {}
	var rest_pos := PackedFloat32Array()
	var rest_rot := PackedFloat32Array()
	var rest_scale := PackedFloat32Array()
	var parents := PackedInt32Array()
	var inverse_bind := PackedFloat32Array()
	rest_pos.resize(count * 3)
	rest_rot.resize(count * 4)
	rest_scale.resize(count * 3)
	parents.resize(count)
	inverse_bind.resize(count * 16)
	for b in count:
		var bone: Dictionary = bones[b]
		var rp: Array = bone.get("rest_position", [0.0, 0.0, 0.0])
		var rr: Array = bone.get("rest_rotation", [0.0, 0.0, 0.0, 1.0])
		var rs: Array = bone.get("rest_scale", [1.0, 1.0, 1.0])
		for k in 3:
			rest_pos[b * 3 + k] = float(rp[k])
			rest_scale[b * 3 + k] = float(rs[k])
		for k in 4:
			rest_rot[b * 4 + k] = float(rr[k])
		parents[b] = int(bone.get("parent", -1))
		var ib: Array = bone.get("inverse_bind", [])
		if ib.size() != 16:
			push_error("skeleton bone %d missing inverse_bind" % b)
			return {}
		for k in 16:
			inverse_bind[b * 16 + k] = float(ib[k])
	return {
		"id": p_id,
		"signature": str(meta.get("compatibility_signature", "")),
		"bone_count": count,
		"rest_pos": rest_pos,
		"rest_rot": rest_rot,
		"rest_scale": rest_scale,
		"parents": parents,
		"inverse_bind": inverse_bind,
	}


## Builds a compatible skeleton variant with different rest transforms and
## recomputed inverse bind matrices (Model C reference-pose test).
func _make_pose_variant_setup(p_base: Dictionary, p_id: String) -> Dictionary:
	var count := int(p_base["bone_count"])
	var base_rest_pos: PackedFloat32Array = p_base["rest_pos"] as PackedFloat32Array
	var base_rest_rot: PackedFloat32Array = p_base["rest_rot"] as PackedFloat32Array
	var rest_pos: PackedFloat32Array = base_rest_pos.duplicate()
	var rest_rot: PackedFloat32Array = base_rest_rot.duplicate()
	var rest_scale: PackedFloat32Array = (p_base["rest_scale"] as PackedFloat32Array).duplicate()
	var parents: PackedInt32Array = (p_base["parents"] as PackedInt32Array).duplicate()
	var inverse_bind: PackedFloat32Array = (p_base["inverse_bind"] as PackedFloat32Array).duplicate()
	var old_world := _compute_rest_worlds(base_rest_pos, base_rest_rot, rest_scale, parents)
	var left_arm := -1
	var hips := -1
	var bones: Array = []
	var parsed = JSON.parse_string(FileAccess.get_file_as_string(_asset_dir.path_join("human-priest_all.skeleton.json")))
	if parsed is Dictionary:
		bones = (parsed as Dictionary).get("bones", [])
	for b in count:
		if b < bones.size():
			var bone_name := str((bones[b] as Dictionary).get("name", ""))
			if bone_name == "LeftArm":
				left_arm = b
			elif bone_name == "Hips":
				hips = b
	if left_arm < 0 or hips < 0:
		push_error("could not locate LeftArm/Hips for synthetic reference-pose variant")
		return {}
	rest_pos[hips * 3 + 1] += 0.08
	var base_q := Quaternion(rest_rot[left_arm * 4], rest_rot[left_arm * 4 + 1], rest_rot[left_arm * 4 + 2], rest_rot[left_arm * 4 + 3])
	var delta_q := Quaternion(0.0, 0.0, sin(0.3), cos(0.3))
	var new_q := (base_q * delta_q).normalized()
	rest_rot[left_arm * 4 + 0] = new_q.x
	rest_rot[left_arm * 4 + 1] = new_q.y
	rest_rot[left_arm * 4 + 2] = new_q.z
	rest_rot[left_arm * 4 + 3] = new_q.w

	var new_world := _compute_rest_worlds(rest_pos, rest_rot, rest_scale, parents)
	for b in count:
		var old_ibm := _row_major16_to_transform(p_base["inverse_bind"] as PackedFloat32Array, b)
		var old_bind := old_world[b] * old_ibm
		var new_ibm := new_world[b].affine_inverse() * old_bind
		var rows := _transform_to_row_major16(new_ibm)
		for k in 16:
			inverse_bind[b * 16 + k] = rows[k]
	return {
		"id": p_id,
		"signature": str(p_base["signature"]),
		"bone_count": count,
		"rest_pos": rest_pos,
		"rest_rot": rest_rot,
		"rest_scale": rest_scale,
		"parents": parents,
		"inverse_bind": inverse_bind,
	}


## Computes global reference transforms from local rest TRS arrays.
func _compute_rest_worlds(p_pos: PackedFloat32Array, p_rot: PackedFloat32Array, p_scale: PackedFloat32Array, p_parents: PackedInt32Array) -> Array[Transform3D]:
	var count := p_parents.size()
	var world: Array[Transform3D] = []
	world.resize(count)
	for b in count:
		var q := Quaternion(p_rot[b * 4], p_rot[b * 4 + 1], p_rot[b * 4 + 2], p_rot[b * 4 + 3]).normalized()
		var basis := Basis(q) * Basis.from_scale(Vector3(p_scale[b * 3], p_scale[b * 3 + 1], p_scale[b * 3 + 2]))
		var local := Transform3D(basis, Vector3(p_pos[b * 3], p_pos[b * 3 + 1], p_pos[b * 3 + 2]))
		var parent := p_parents[b]
		world[b] = local if parent < 0 else world[parent] * local
	return world


## Converts a Transform3D into 16 row-major floats matching the compute shader.
func _transform_to_row_major16(p_t: Transform3D) -> Array[float]:
	var b := p_t.basis
	return [
		b.x.x, b.y.x, b.z.x, p_t.origin.x,
		b.x.y, b.y.y, b.z.y, p_t.origin.y,
		b.x.z, b.y.z, b.z.z, p_t.origin.z,
		0.0, 0.0, 0.0, 1.0,
	]


## Converts 16 row-major floats at bone p_bone into a Transform3D.
func _row_major16_to_transform(p_rows: PackedFloat32Array, p_bone: int) -> Transform3D:
	var o := p_bone * 16
	var col_x := Vector3(p_rows[o + 0], p_rows[o + 4], p_rows[o + 8])
	var col_y := Vector3(p_rows[o + 1], p_rows[o + 5], p_rows[o + 9])
	var col_z := Vector3(p_rows[o + 2], p_rows[o + 6], p_rows[o + 10])
	return Transform3D(Basis(col_x, col_y, col_z), Vector3(p_rows[o + 3], p_rows[o + 7], p_rows[o + 11]))


## Creates the RD compute pipeline, unified skeleton buffers, palette texture and uniforms.
func _setup_rendering_device() -> bool:
	_rd = RenderingServer.get_rendering_device()
	if _rd == null:
		_fail("no RenderingDevice (Forward+/Vulkan or WebGPU required)")
		return false
	var source := RDShaderSource.new()
	source.source_compute = _read_text_without_bom(COMPUTE_SHADER_PATH)
	var spirv := _rd.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		_fail("Bone VAT crowd compute compile error: %s" % (spirv.compile_error_compute if spirv != null else "null"))
		return false
	_compute_shader = _rd.shader_create_from_spirv(spirv, "bonevat_crowd_palette")
	if not _compute_shader.is_valid():
		_fail("failed to create crowd compute shader")
		return false
	_compute_pipeline = _rd.compute_pipeline_create(_compute_shader)
	if not _compute_pipeline.is_valid():
		_fail("failed to create crowd compute pipeline")
		return false

	var sampler_state := RDSamplerState.new()
	sampler_state.mag_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.min_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.mip_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	sampler_state.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	_sampler = _rd.sampler_create(sampler_state)

	var anim_format := RDTextureFormat.new()
	anim_format.width = int(_animation_meta.get("width", 0))
	anim_format.height = int(_animation_meta.get("height", 0))
	anim_format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	anim_format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	_anim_texture = _rd.texture_create(anim_format, RDTextureView.new(), [_anim_image_data])
	if not _anim_texture.is_valid():
		_fail("failed to create crowd animation RD texture")
		return false
	if not _build_unified_skeleton_buffers():
		return false
	if not _create_palette_texture():
		return false
	var uniforms: Array[RDUniform] = []
	var anim_uniform := RDUniform.new()
	anim_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	anim_uniform.binding = 0
	anim_uniform.add_id(_sampler)
	anim_uniform.add_id(_anim_texture)
	uniforms.append(anim_uniform)
	_append_buffer_uniform(uniforms, 1, _skeleton_info_buffer)
	_append_buffer_uniform(uniforms, 2, _skeleton_ref_buffer)
	_append_buffer_uniform(uniforms, 3, _parents_buffer)
	_append_buffer_uniform(uniforms, 4, _inverse_bind_buffer)
	_append_buffer_uniform(uniforms, 5, _clips_buffer)
	_append_buffer_uniform(uniforms, 6, _poses_buffer)
	var palette_uniform := RDUniform.new()
	palette_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	palette_uniform.binding = 7
	palette_uniform.add_id(_palette_texture)
	uniforms.append(palette_uniform)
	_uniform_set = _rd.uniform_set_create(uniforms, _compute_shader, 0)
	if not _uniform_set.is_valid():
		_fail("failed to create crowd compute uniform set")
		return false
	_skin_shader = load(SKIN_SHADER_PATH) as Shader
	if _skin_shader == null:
		_fail("failed to load crowd skin shader")
		return false
	return true


## Packs all skeleton reference/inverse-bind setups into unified storage buffers.
func _build_unified_skeleton_buffers() -> bool:
	var info_bytes := PackedByteArray()
	info_bytes.resize(_skeleton_setups.size() * 16)
	var ref_floats := PackedFloat32Array()
	var all_parents := PackedInt32Array()
	var all_bind := PackedFloat32Array()
	var bone_offset := 0
	for setup_index in _skeleton_setups.size():
		var setup := _skeleton_setups[setup_index]
		var count := int(setup["bone_count"])
		var info_offset := setup_index * 16
		info_bytes.encode_u32(info_offset + 0, bone_offset)
		info_bytes.encode_u32(info_offset + 4, bone_offset)
		info_bytes.encode_u32(info_offset + 8, bone_offset)
		info_bytes.encode_u32(info_offset + 12, count)
		var pos: PackedFloat32Array = setup["rest_pos"]
		var rot: PackedFloat32Array = setup["rest_rot"]
		var scale: PackedFloat32Array = setup["rest_scale"]
		var parents: PackedInt32Array = setup["parents"]
		var ib: PackedFloat32Array = setup["inverse_bind"]
		for b in count:
			ref_floats.append(pos[b * 3 + 0])
			ref_floats.append(pos[b * 3 + 1])
			ref_floats.append(pos[b * 3 + 2])
			ref_floats.append(0.0)
			for k in 4:
				ref_floats.append(rot[b * 4 + k])
			ref_floats.append(scale[b * 3 + 0])
			ref_floats.append(scale[b * 3 + 1])
			ref_floats.append(scale[b * 3 + 2])
			ref_floats.append(0.0)
			all_parents.append(parents[b])
			for k in 16:
				all_bind.append(ib[b * 16 + k])
		bone_offset += count
	var clips_bytes := PackedByteArray()
	clips_bytes.resize(_clip_meta_by_index.size() * 16)
	for i in _clip_meta_by_index.size():
		var clip := _clip_meta_by_index[i]
		clips_bytes.encode_u32(i * 16 + 0, int(clip.get("row_offset", 0)))
		clips_bytes.encode_u32(i * 16 + 4, int(clip.get("frame_count", 0)))
		clips_bytes.encode_u32(i * 16 + 8, 1 if bool(clip.get("looping", true)) else 0)
		clips_bytes.encode_u32(i * 16 + 12, 0)
	_skeleton_info_buffer = _rd.storage_buffer_create(info_bytes.size(), info_bytes)
	_skeleton_ref_buffer = _rd.storage_buffer_create(ref_floats.size() * 4, ref_floats.to_byte_array())
	_parents_buffer = _rd.storage_buffer_create(all_parents.size() * 4, all_parents.to_byte_array())
	_inverse_bind_buffer = _rd.storage_buffer_create(all_bind.size() * 4, all_bind.to_byte_array())
	_clips_buffer = _rd.storage_buffer_create(clips_bytes.size(), clips_bytes)
	var pose_zero := PackedByteArray()
	pose_zero.resize(_pose_capacity * 16)
	_poses_buffer = _rd.storage_buffer_create(pose_zero.size(), pose_zero)
	for rid in [_skeleton_info_buffer, _skeleton_ref_buffer, _parents_buffer, _inverse_bind_buffer, _clips_buffer, _poses_buffer]:
		if not rid.is_valid():
			_fail("failed to create crowd RD buffer")
			return false
	return true


## Creates the persistent RGBA32F palette texture sized for the pose capacity.
func _create_palette_texture() -> bool:
	var format := RDTextureFormat.new()
	format.width = _palette_width
	format.height = _pose_capacity
	format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
	format.usage_bits = (
		RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
		| RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
		| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	)
	if not _rd.texture_is_format_supported_for_usage(format.format, format.usage_bits):
		_fail("RGBA32F storage+sampling palette texture unsupported on this device")
		return false
	_palette_texture = _rd.texture_create(format, RDTextureView.new())
	if not _palette_texture.is_valid():
		_fail("failed to create crowd palette texture")
		return false
	_palette_view = Texture2DRD.new()
	_palette_view.texture_rd_rid = _palette_texture
	return true


## Appends a storage-buffer uniform binding to a uniform list.
func _append_buffer_uniform(p_uniforms: Array[RDUniform], p_binding: int, p_buffer: RID) -> void:
	var uniform := RDUniform.new()
	uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	uniform.binding = p_binding
	uniform.add_id(p_buffer)
	p_uniforms.append(uniform)


## Creates four texture/tint material appearances sharing the palette texture.
func _setup_materials() -> bool:
	for variant_index in MATERIAL_TINTS.size():
		var image := Image.create(16, 16, false, Image.FORMAT_RGBA8)
		for y in 16:
			for x in 16:
				var c := Color(1, 1, 1, 1)
				if variant_index == 1:
					c = Color(1.0, 0.86, 0.78) if ((x / 4 + y / 4) % 2 == 0) else Color(0.92, 0.92, 0.92)
				elif variant_index == 2:
					c = Color(0.82, 0.9, 1.0) if ((x + y) % 8 < 4) else Color(0.94, 0.94, 0.94)
				elif variant_index == 3:
					c = Color(0.84, 1.0, 0.84) if ((x / 4 + y / 8) % 2 == 0) else Color(1.0, 1.0, 1.0)
				image.set_pixel(x, y, c)
		var texture := ImageTexture.create_from_image(image)
		var material := ShaderMaterial.new()
		material.shader = _skin_shader
		material.set_shader_parameter("palette_tex", _palette_view)
		material.set_shader_parameter("albedo_tex", texture)
		material.set_shader_parameter("tint", MATERIAL_TINTS[variant_index])
		_materials.append(material)
	return true


## Model type used by character p_index for the active scenario.
func _model_type_for_index(p_index: int) -> int:
	if _scenario == "D":
		return p_index % MODEL_DEFS.size()
	return 0


## Material variant used by character p_index for the active scenario.
func _material_for_index(p_index: int, p_model_type: int) -> int:
	if _scenario == "D":
		return (p_index / MODEL_DEFS.size()) % _materials.size()
	return p_index % _materials.size()


## Instantiates and configures all crowd characters in a grid.
func _setup_characters() -> bool:
	for i in _count:
		var model_type := _model_type_for_index(i)
		var material_index := _material_for_index(i, model_type)
		var def: Dictionary = MODEL_DEFS[model_type]
		var glb_path := str(def["glb"])
		if not _scenes_cache.has(glb_path):
			var scene := load(glb_path) as PackedScene
			if scene == null:
				_fail("failed to load model scene %s" % glb_path)
				return false
			_scenes_cache[glb_path] = scene
		var root := (_scenes_cache[glb_path] as PackedScene).instantiate() as Node3D
		if root == null:
			_fail("model scene root is not Node3D: %s" % glb_path)
			return false
		var meshes: Array[MeshInstance3D] = []
		_collect_skinned_meshes(root, meshes)
		if meshes.is_empty():
			_fail("model has no skinned meshes: %s" % glb_path)
			return false
		for mesh_instance in meshes:
			mesh_instance.skin = null
			mesh_instance.skeleton = NodePath("")
			mesh_instance.material_override = _materials[material_index]
			mesh_instance.set_instance_shader_parameter("pose_id", 0)
			mesh_instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		var col := i % _grid_cols
		var row := i / _grid_cols
		var x := (float(col) - float(_grid_cols - 1) * 0.5) * GRID_SPACING
		var z := (float(row) - float(_grid_rows - 1) * 0.5) * GRID_SPACING
		root.position = Vector3(x, 0.0, z)
		add_child(root)
		_characters.append({
			"root": root,
			"meshes": meshes,
			"model_type": model_type,
			"skeleton_index": model_type,
			"material_index": material_index,
			"pose_id": -1,
		})
	return true


## Recursively collects skinned MeshInstance3D nodes and hides props.
func _collect_skinned_meshes(p_node: Node, r_meshes: Array[MeshInstance3D]) -> void:
	if p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null and mesh_instance.skin != null:
			r_meshes.append(mesh_instance)
		else:
			mesh_instance.visible = false
	for child in p_node.get_children():
		_collect_skinned_meshes(child, r_meshes)


## Returns a deterministic pseudo-random unit float for a character index.
func _hash_unit_float(p_value: int) -> float:
	var x := (p_value * 2654435761 + 374761393) & 0xFFFFFFFF
	x = ((x ^ (x >> 13)) * 1274126177) & 0xFFFFFFFF
	x = (x ^ (x >> 16)) & 0xFFFFFFFF
	return float(x) / 4294967296.0


## Builds a stratified continuous phase (slot + jitter) so exact times stay
## distinct while phases vary independently across characters.
func _stratified_phase(p_index: int, p_slot: int, p_slot_count: int) -> float:
	var count := maxi(p_slot_count, 1)
	var jitter := _hash_unit_float(p_index)
	return (float(p_slot) + 0.1 + 0.8 * jitter) / float(count)


## Builds the exact continuous animation state for one character and sample offset.
func _character_state(p_index: int, p_char: Dictionary, p_phase_offset: float) -> Dictionary:
	var clip_index := _clip_indices[0]
	var base_phase := 0.37
	if _scenario == "A":
		base_phase = _stratified_phase(p_index, p_index, _count)
	elif _scenario == "B":
		var clip_count := _clip_indices.size()
		var clip_slot := p_index % clip_count
		clip_index = _clip_indices[clip_slot]
		var local_index := p_index / clip_count
		var local_count := ((_count - 1 - clip_slot) / clip_count) + 1
		base_phase = _stratified_phase(p_index, local_index, local_count)
	elif _scenario == "C":
		base_phase = 0.37
	else:
		var model_count := MODEL_DEFS.size()
		var model_slot := p_index % model_count
		var local_index := p_index / model_count
		var local_count := ((_count - 1 - model_slot) / model_count) + 1
		base_phase = _stratified_phase(p_index, local_index, local_count)
	var clip := _clip_meta_by_index[clip_index]
	var duration := float(clip.get("duration", 1.0))
	var looping := bool(clip.get("looping", true))
	var shifted_phase := base_phase + p_phase_offset
	var effective_phase := fposmod(shifted_phase, 1.0) if looping else clampf(shifted_phase, 0.0, 1.0)
	var time := fposmod(effective_phase * duration, duration) if looping else effective_phase * duration
	return {
		"clip_index": clip_index,
		"time": time,
		"phase": effective_phase,
		"duration": duration,
		"looping": looping,
		"skeleton_index": int(p_char["skeleton_index"]),
		"speed": 1.0,
		"blend_state": 0,
		"procedural": 0,
	}


## Maps a looping state to the nearest phase bucket centre and records the
## resulting time and circular phase error. Non-looping/bucket=0 stays exact.
func _quantize_state(p_state: Dictionary, p_buckets: int) -> Dictionary:
	var result := p_state.duplicate()
	if p_buckets <= 0 or not bool(p_state["looping"]):
		result["effective_phase"] = float(p_state["phase"])
		result["phase_bucket"] = -1
		result["phase_error_cycles"] = 0.0
		result["phase_error_seconds"] = 0.0
		return result
	var phase := fposmod(float(p_state["phase"]), 1.0)
	var bucket := int(floor(phase * float(p_buckets) + 0.5)) % p_buckets
	var quantized_phase := float(bucket) / float(p_buckets)
	var raw_diff := absf(quantized_phase - phase)
	var error_cycles := minf(raw_diff, 1.0 - raw_diff)
	var duration := float(p_state["duration"])
	result["time"] = fposmod(quantized_phase * duration, duration)
	result["effective_phase"] = quantized_phase
	result["phase_bucket"] = bucket
	result["phase_error_cycles"] = error_cycles
	result["phase_error_seconds"] = error_cycles * duration
	return result


## Groups crowd states using the selected phase bucket count, uploads the pose
## list, dispatches one batched compute pass, then binds changed pose ids.
func _update_crowd(p_phase_offset: float, p_buckets: int) -> Dictionary:
	var start_usec := Time.get_ticks_usec()
	_pose_key_to_id.clear()
	_pose_share_counts.fill(0)
	var unique_count := 0
	var mesh_instances := 0
	for i in _characters.size():
		var char := _characters[i]
		var exact_state := _character_state(i, char, p_phase_offset)
		var state := _quantize_state(exact_state, p_buckets)
		var time_key := int(round(float(state["time"]) * 1000000.0))
		var key := "%d|%d|%d|%.3f|%d|%d" % [
			int(state["skeleton_index"]), int(state["clip_index"]), time_key,
			float(state["speed"]), int(state["blend_state"]), int(state["procedural"]),
		]
		var pose_id := -1
		if _pose_key_to_id.has(key):
			pose_id = int(_pose_key_to_id[key])
		else:
			pose_id = unique_count
			if pose_id >= _pose_capacity:
				_fail("unique pose count exceeds persistent palette capacity %d" % _pose_capacity)
				return {}
			_pose_key_to_id[key] = pose_id
			var offset := pose_id * 16
			_pose_bytes.encode_u32(offset + 0, int(state["clip_index"]))
			_pose_bytes.encode_float(offset + 4, float(state["time"]))
			_pose_bytes.encode_float(offset + 8, _sample_rate)
			_pose_bytes.encode_u32(offset + 12, int(state["skeleton_index"]))
			_pose_skeletons[pose_id] = int(state["skeleton_index"])
			unique_count += 1
		_pose_share_counts[pose_id] += 1
		_assigned_pose_ids[i] = pose_id
		mesh_instances += (char["meshes"] as Array).size()
	var max_share := 0
	var min_share := _count
	var unique_by_skeleton := {}
	for p in unique_count:
		var share := _pose_share_counts[p]
		max_share = maxi(max_share, share)
		min_share = mini(min_share, share)
		var skeleton_key := str(_pose_skeletons[p])
		unique_by_skeleton[skeleton_key] = int(unique_by_skeleton.get(skeleton_key, 0)) + 1
	unique_count = maxi(unique_count, 0)
	if unique_count == 0:
		_fail("crowd produced no poses")
		return {}
	var upload_bytes := unique_count * 16
	_pose_bytes_used = upload_bytes
	_rd.buffer_update(_poses_buffer, 0, upload_bytes, _pose_bytes)
	var list := _rd.compute_list_begin()
	_rd.compute_list_bind_compute_pipeline(list, _compute_pipeline)
	_rd.compute_list_bind_uniform_set(list, _uniform_set, 0)
	_rd.compute_list_dispatch(list, unique_count, 1, 1)
	_rd.compute_list_end()
	var grouping_ms := float(Time.get_ticks_usec() - start_usec) / 1000.0
	var assign_start_usec := Time.get_ticks_usec()
	var state_changed := 0
	for i in _characters.size():
		var char := _characters[i]
		var pose_id := _assigned_pose_ids[i]
		if int(char["pose_id"]) == pose_id:
			continue
		char["pose_id"] = pose_id
		state_changed += 1
		for mesh_variant in (char["meshes"] as Array):
			(mesh_variant as MeshInstance3D).set_instance_shader_parameter("pose_id", pose_id)
	var assignment_ms := float(Time.get_ticks_usec() - assign_start_usec) / 1000.0
	return {
		"characters": _count,
		"phase_buckets": p_buckets,
		"unique_poses": unique_count,
		"max_share": max_share,
		"min_share": min_share,
		"duplicate_pose_avoided": _count - unique_count,
		"compute_dispatches": 1,
		"compute_workgroups": unique_count,
		"mesh_instances": mesh_instances,
		"pose_assignments_changed": state_changed,
		"grouping_time_ms": grouping_ms,
		"assignment_time_ms": assignment_ms,
		"update_time_ms": grouping_ms + assignment_ms,
		"pose_upload_bytes": upload_bytes,
		"palette_memory_bytes": _palette_width * _pose_capacity * 16,
		"pose_capacity": _pose_capacity,
		"unique_by_skeleton": unique_by_skeleton,
	}


## Builds the report skeleton for a validation run.
func _make_report_header() -> Dictionary:
	return {
		"scenario": _scenario,
		"count": _count,
		"phase_buckets": _phase_buckets,
		"samples": [],
		"driver": RenderingServer.get_current_rendering_driver_name(),
		"method": RenderingServer.get_current_rendering_method(),
		"adapter": RenderingServer.get_video_adapter_name(),
		"skeleton_setups": _skeleton_setups.size(),
		"material_variants": _materials.size(),
		"palette_capacity": _pose_capacity,
		"palette_memory_bytes": _palette_width * _pose_capacity * 16,
	}


## Runs exact-vs-quantised validation samples, assertions and report output.
func _run_validation() -> void:
	await get_tree().process_frame
	DirAccess.make_dir_recursive_absolute(_shot_dir)
	var background_png := _shot_dir.path_join("background.png")
	var background_image := await _capture_background(background_png)
	if background_image == null:
		_fail("failed to capture background reference image")
		return
	var report := _make_report_header()
	report["background_png"] = background_png
	var errors: Array[String] = []
	var summary_samples: Array[Dictionary] = []
	var last_exact_stats := {}
	var last_quant_stats := {}
	for sample_index in _sample_count:
		var offset := float(sample_index) * 0.11
		var sample_result := await _run_sample(sample_index, offset, background_image)
		if sample_result.is_empty():
			return
		var exact_stats: Dictionary = sample_result["exact_stats"]
		var quant_stats: Dictionary = sample_result["quant_stats"]
		last_exact_stats = exact_stats
		last_quant_stats = quant_stats
		(report["samples"] as Array).append(sample_result["sample_report"])
		var summary: Dictionary = sample_result["summary"]
		summary_samples.append(summary)
		for err in sample_result.get("errors", []):
			errors.append("sample %d: %s" % [sample_index, str(err)])
		print("BONEVAT_M5_SAMPLE scenario=%s count=%d buckets=%d sample=%d exact_unique=%d quant_unique=%d reduction=%d max_phase_err_cycles=%.6f exact_group_ms=%.3f quant_group_ms=%.3f max_palette_err=%.6f min_mask_iou=%.6f mask_diff_px=%d" % [
			_scenario, _count, _phase_buckets, sample_index,
			int(exact_stats["unique_poses"]), int(quant_stats["unique_poses"]),
			int(exact_stats["unique_poses"]) - int(quant_stats["unique_poses"]),
			float(summary.get("phase_error_cycles_max", 0.0)),
			float(exact_stats["grouping_time_ms"]), float(quant_stats["grouping_time_ms"]),
			float(summary.get("palette_max_matrix_element_error", 0.0)),
			float(summary.get("mask_iou", 1.0)),
			int(summary.get("mask_diff_pixels", 0)),
		])
	report["summary"] = _summarize_phase_samples(summary_samples)
	report["last_exact_stats"] = last_exact_stats
	report["last_quantized_stats"] = last_quant_stats
	report["assertions_ok"] = errors.is_empty()
	report["errors"] = errors
	var report_path := _shot_dir.path_join("bonevat_m5_report_%s_%d_b%d.json" % [_scenario, _count, _phase_buckets])
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file == null:
		_fail("failed to open report output: %s" % report_path)
		return
	file.store_string(JSON.stringify(report, "  "))
	file.close()
	var summary: Dictionary = report["summary"]
	print("BONEVAT_M5_RESULT scenario=%s count=%d buckets=%d samples=%d exact_unique=%d quant_unique=%d reduction=%d max_phase_err_cycles=%.6f exact_group_ms=%.3f quant_group_ms=%.3f max_palette_err=%.6f min_mask_iou=%.6f assertions_ok=%s report=%s" % [
		_scenario, _count, _phase_buckets, _sample_count,
		int(last_exact_stats.get("unique_poses", 0)), int(last_quant_stats.get("unique_poses", 0)),
		int(last_exact_stats.get("unique_poses", 0)) - int(last_quant_stats.get("unique_poses", 0)),
		float(summary.get("max_phase_error_cycles", 0.0)),
		float(summary.get("exact_grouping_time_ms_mean", 0.0)),
		float(summary.get("quantized_grouping_time_ms_mean", 0.0)),
		float(summary.get("max_palette_matrix_element_error", 0.0)),
		float(summary.get("min_mask_iou", 1.0)),
		str(errors.is_empty()), report_path,
	])
	for err in errors:
		push_error(err)
	await _shutdown_and_quit(0 if errors.is_empty() else 1)


## Runs one exact/quantised validation sample and returns its report and errors.
func _run_sample(p_sample_index: int, p_phase_offset: float, p_background: Image) -> Dictionary:
	var exact_stats := _update_crowd(p_phase_offset, 0)
	if exact_stats.is_empty():
		return {}
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var exact_png := _shot_dir.path_join("exact_%s_b%d_%02d.png" % [_scenario, _phase_buckets, p_sample_index])
	var exact_image := _capture_png_image(exact_png)
	var exact_palette := _rd.texture_get_data(_palette_texture, 0)
	var exact_pose_ids := _assigned_pose_ids.duplicate()
	var exact_states := _snapshot_states(p_phase_offset)
	var quant_stats := _update_crowd(p_phase_offset, _phase_buckets)
	if quant_stats.is_empty():
		return {}
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var quant_png := _shot_dir.path_join("quant_%s_b%d_%02d.png" % [_scenario, _phase_buckets, p_sample_index])
	var quant_image := _capture_png_image(quant_png)
	var quant_palette := _rd.texture_get_data(_palette_texture, 0)
	var quant_pose_ids := _assigned_pose_ids.duplicate()
	var quant_states := _snapshot_quantized_states(exact_states)
	var image_result := _compare_phase_images(exact_image, quant_image, p_background)
	var exact_readback := _validate_palette_data(exact_palette, exact_pose_ids)
	var quant_readback := _validate_palette_data(quant_palette, quant_pose_ids)
	var palette_result := _compare_exact_vs_quantized_palette(
		exact_palette, quant_palette, exact_pose_ids, quant_pose_ids)
	var phase_result := _compute_phase_metrics(exact_states, quant_states)
	var mixed_result := {}
	if _scenario == "D":
		mixed_result = _validate_mixed_phase(quant_states, quant_pose_ids)
	var errors := _collect_sample_errors(
		exact_stats, quant_stats, exact_states, quant_states,
		exact_readback, quant_readback, palette_result, image_result, mixed_result)
	var sample_report := {
		"sample": p_sample_index,
		"phase_offset": p_phase_offset,
		"exact_png": exact_png,
		"quant_png": quant_png,
		"exact_stats": exact_stats,
		"quantized_stats": quant_stats,
		"phase": phase_result,
		"image": image_result,
		"palette": palette_result,
		"exact_palette_readback": exact_readback,
		"quantized_palette_readback": quant_readback,
		"mixed_validation": mixed_result,
	}
	var exact_unique := int(exact_stats["unique_poses"])
	var quant_unique := int(quant_stats["unique_poses"])
	var summary := {
		"exact_unique_poses": exact_unique,
		"quantized_unique_poses": quant_unique,
		"unique_pose_reduction": exact_unique - quant_unique,
		"unique_pose_reduction_ratio": float(exact_unique) / float(quant_unique) if quant_unique > 0 else 1.0,
		"exact_grouping_time_ms": float(exact_stats["grouping_time_ms"]),
		"quantized_grouping_time_ms": float(quant_stats["grouping_time_ms"]),
		"exact_assignment_time_ms": float(exact_stats["assignment_time_ms"]),
		"quantized_assignment_time_ms": float(quant_stats["assignment_time_ms"]),
		"phase_error_cycles_max": float(phase_result["phase_error_cycles_max"]),
		"phase_error_cycles_mean": float(phase_result["phase_error_cycles_mean"]),
		"phase_error_seconds_max": float(phase_result["phase_error_seconds_max"]),
		"phase_error_seconds_mean": float(phase_result["phase_error_seconds_mean"]),
		"distinct_clip_phase_buckets": int(phase_result["distinct_clip_phase_buckets"]),
		"max_characters_per_bucket": int(phase_result["max_characters_per_bucket"]),
		"palette_max_matrix_element_error": float(palette_result.get("max_matrix_element_error", 0.0)),
		"palette_max_bone_position_error": float(palette_result.get("max_bone_position_error", 0.0)),
		"palette_mean_matrix_element_error": float(palette_result.get("mean_matrix_element_error", 0.0)),
		"mask_iou": float(image_result.get("mask_iou", 0.0)),
		"mask_diff_pixels": int(image_result.get("mask_diff_pixels", -1)),
		"pixels_diff_gt16": int(image_result.get("pixels_diff_gt16", -1)),
	}
	return {
		"exact_stats": exact_stats,
		"quant_stats": quant_stats,
		"sample_report": sample_report,
		"summary": summary,
		"errors": errors,
	}


## Captures the exact continuous state for every character at one sample offset.
func _snapshot_states(p_phase_offset: float) -> Array[Dictionary]:
	var states: Array[Dictionary] = []
	for i in _characters.size():
		states.append(_character_state(i, _characters[i], p_phase_offset))
	return states


## Maps a snapshot of exact states through the configured phase quantisation.
func _snapshot_quantized_states(p_exact_states: Array[Dictionary]) -> Array[Dictionary]:
	var states: Array[Dictionary] = []
	for state in p_exact_states:
		states.append(_quantize_state(state, _phase_buckets))
	return states


## Captures a background reference image with all crowd roots hidden.
func _capture_background(p_path: String) -> Image:
	for char in _characters:
		var root := char.get("root", null) as Node3D
		if root != null:
			root.visible = false
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var image := _capture_png_image(p_path)
	for char in _characters:
		var root := char.get("root", null) as Node3D
		if root != null:
			root.visible = true
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	return image


## Captures and saves the viewport image, returning it for comparisons.
func _capture_png_image(p_path: String) -> Image:
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("viewport capture returned null")
		return null
	image.save_png(p_path)
	return image


## Compares exact and quantised captures using a hidden-crowd background mask.
func _compare_phase_images(p_exact: Image, p_quant: Image, p_background: Image) -> Dictionary:
	if p_exact == null or p_quant == null or p_background == null:
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	if p_exact.get_size() != p_quant.get_size() or p_exact.get_size() != p_background.get_size():
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	var exact_image := p_exact.duplicate() as Image
	var quant_image := p_quant.duplicate() as Image
	var background_image := p_background.duplicate() as Image
	if exact_image.get_format() != Image.FORMAT_RGBA8:
		exact_image.convert(Image.FORMAT_RGBA8)
		quant_image.convert(Image.FORMAT_RGBA8)
		background_image.convert(Image.FORMAT_RGBA8)
	var a := exact_image.get_data()
	var b := quant_image.get_data()
	var bg := background_image.get_data()
	if a.size() != b.size() or a.size() != bg.size():
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	var exact_pixels := 0
	var quant_pixels := 0
	var intersection := 0
	var union := 0
	var pixels_gt16 := 0
	var max_channel_diff := 0.0
	var channel_diff_sum := 0.0
	var pixel_count := a.size() / 4
	var i := 0
	for pixel in pixel_count:
		var ar := int(a[i])
		var ag := int(a[i + 1])
		var ab := int(a[i + 2])
		var br := int(b[i])
		var bg_c := int(b[i + 1])
		var bb := int(b[i + 2])
		var cr := int(bg[i])
		var cg := int(bg[i + 1])
		var cb := int(bg[i + 2])
		var in_exact := maxi(maxi(absi(ar - cr), absi(ag - cg)), absi(ab - cb)) > FOREGROUND_THRESHOLD
		var in_quant := maxi(maxi(absi(br - cr), absi(bg_c - cg)), absi(bb - cb)) > FOREGROUND_THRESHOLD
		if in_exact:
			exact_pixels += 1
		if in_quant:
			quant_pixels += 1
		if in_exact and in_quant:
			intersection += 1
		if in_exact or in_quant:
			union += 1
			channel_diff_sum += float(absi(ar - br) + absi(ag - bg_c) + absi(ab - bb)) / 3.0
		var dmax := maxi(maxi(absi(ar - br), absi(ag - bg_c)), absi(ab - bb))
		if dmax > PIXEL_DIFF_REPORT_THRESHOLD:
			pixels_gt16 += 1
		max_channel_diff = maxf(max_channel_diff, float(dmax))
		i += 4
	var iou := float(intersection) / float(union) if union > 0 else 1.0
	return {
		"valid": true,
		"exact_foreground_pixels": exact_pixels,
		"quantized_foreground_pixels": quant_pixels,
		"mask_intersection": intersection,
		"mask_union": union,
		"mask_iou": iou,
		"mask_diff_pixels": union - intersection,
		"pixels_diff_gt16": pixels_gt16,
		"max_channel_diff": max_channel_diff,
		"mean_channel_diff_union": channel_diff_sum / float(union) if union > 0 else 0.0,
	}


## Checks palette readback size/finiteness over the active pose rows.
func _validate_palette_data(p_data: PackedByteArray, p_pose_ids: PackedInt32Array) -> Dictionary:
	var expected_bytes := _palette_width * _pose_capacity * 16
	if p_data.size() != expected_bytes:
		return {"ok": false, "reason": "palette readback size %d expected %d" % [p_data.size(), expected_bytes]}
	var active_poses := 0
	for pose_id in p_pose_ids:
		active_poses = maxi(active_poses, int(pose_id) + 1)
	var nonfinite := 0
	var max_abs := 0.0
	var active_floats := _palette_width * active_poses * 4
	for f in active_floats:
		var v := p_data.decode_float(f * 4)
		if not is_finite(v):
			nonfinite += 1
		else:
			max_abs = maxf(max_abs, absf(v))
	return {
		"ok": nonfinite == 0,
		"reason": "nonfinite palette values" if nonfinite > 0 else "",
		"active_poses": active_poses,
		"nonfinite_values": nonfinite,
		"max_abs_value": max_abs,
	}


## Compares each character's exact and quantised GPU skin-palette matrices.
func _compare_exact_vs_quantized_palette(
	p_exact_data: PackedByteArray,
	p_quant_data: PackedByteArray,
	p_exact_pose_ids: PackedInt32Array,
	p_quant_pose_ids: PackedInt32Array
) -> Dictionary:
	var expected_bytes := _palette_width * _pose_capacity * 16
	if p_exact_data.size() != expected_bytes or p_quant_data.size() != expected_bytes:
		return {"ok": false, "reason": "palette readback size mismatch"}
	var max_element_error := 0.0
	var max_position_error := 0.0
	var max_error_bone := -1
	var sum_abs_error := 0.0
	var element_count := 0
	for i in _characters.size():
		var exact_pose := int(p_exact_pose_ids[i])
		var quant_pose := int(p_quant_pose_ids[i])
		if exact_pose < 0 or quant_pose < 0 or exact_pose >= _pose_capacity or quant_pose >= _pose_capacity:
			return {"ok": false, "reason": "character %d pose id out of range" % i}
		var char := _characters[i]
		var skeleton_index := int(char["skeleton_index"])
		var bone_count := int(_skeleton_setups[skeleton_index]["bone_count"])
		var exact_pose_base := exact_pose * _palette_width * 16
		var quant_pose_base := quant_pose * _palette_width * 16
		for bone in bone_count:
			var exact_bone_base := exact_pose_base + bone * 3 * 16
			var quant_bone_base := quant_pose_base + bone * 3 * 16
			var exact_pos := [0.0, 0.0, 0.0]
			var quant_pos := [0.0, 0.0, 0.0]
			for row in 3:
				for column in 4:
					var offset := row * 16 + column * 4
					var e := p_exact_data.decode_float(exact_bone_base + offset)
					var q := p_quant_data.decode_float(quant_bone_base + offset)
					var diff := absf(e - q)
					if diff > max_element_error:
						max_element_error = diff
						max_error_bone = bone
					sum_abs_error += diff
					element_count += 1
					if column == 3:
						exact_pos[row] = e
						quant_pos[row] = q
			var dx := float(exact_pos[0]) - float(quant_pos[0])
			var dy := float(exact_pos[1]) - float(quant_pos[1])
			var dz := float(exact_pos[2]) - float(quant_pos[2])
			var position_error := sqrt(dx * dx + dy * dy + dz * dz)
			max_position_error = maxf(max_position_error, position_error)
	var mean_error := sum_abs_error / float(element_count) if element_count > 0 else 0.0
	return {
		"ok": true,
		"max_matrix_element_error": max_element_error,
		"max_bone_position_error": max_position_error,
		"mean_matrix_element_error": mean_error,
		"compared_elements": element_count,
		"max_error_bone": max_error_bone,
	}


## Computes circular phase error and bucket population metrics for a sample.
func _compute_phase_metrics(p_exact_states: Array[Dictionary], p_quant_states: Array[Dictionary]) -> Dictionary:
	var max_cycles := 0.0
	var max_seconds := 0.0
	var sum_cycles := 0.0
	var sum_seconds := 0.0
	var bucket_usage := {}
	var max_bucket_population := 0
	for i in p_quant_states.size():
		var state := p_quant_states[i]
		var err_cycles := float(state.get("phase_error_cycles", 0.0))
		var err_seconds := float(state.get("phase_error_seconds", 0.0))
		max_cycles = maxf(max_cycles, err_cycles)
		max_seconds = maxf(max_seconds, err_seconds)
		sum_cycles += err_cycles
		sum_seconds += err_seconds
		var bucket := int(state.get("phase_bucket", -1))
		if bucket < 0:
			continue
		var key := "%d|%d" % [int(state["clip_index"]), bucket]
		bucket_usage[key] = int(bucket_usage.get(key, 0)) + 1
		max_bucket_population = maxi(max_bucket_population, int(bucket_usage[key]))
	var count := maxi(p_quant_states.size(), 1)
	return {
		"phase_error_cycles_max": max_cycles,
		"phase_error_cycles_mean": sum_cycles / float(count),
		"phase_error_seconds_max": max_seconds,
		"phase_error_seconds_mean": sum_seconds / float(count),
		"distinct_clip_phase_buckets": bucket_usage.size(),
		"max_characters_per_bucket": max_bucket_population,
		"clip_phase_bucket_counts": bucket_usage,
		"exact_state_count": p_exact_states.size(),
	}


## Counts independent unique state keys from a state snapshot for grouping checks.
func _count_unique_state_keys(p_states: Array[Dictionary]) -> int:
	var keys := {}
	for state in p_states:
		var time_key := int(round(float(state["time"]) * 1000000.0))
		var key := "%d|%d|%d|%.3f|%d|%d" % [
			int(state["skeleton_index"]), int(state["clip_index"]), time_key,
			float(state["speed"]), int(state["blend_state"]), int(state["procedural"]),
		]
		keys[key] = true
	return keys.size()


## Validates mode stats/grouping consistency and returns error messages.
func _validate_mode_stats(
	p_stats: Dictionary,
	p_states: Array[Dictionary],
	p_label: String,
	p_expected_exact_count: int,
	p_is_exact: bool
) -> Array[String]:
	var errors: Array[String] = []
	var unique := int(p_stats.get("unique_poses", 0))
	if int(p_stats.get("compute_dispatches", 0)) != 1:
		errors.append("%s expected exactly one compute dispatch" % p_label)
	if int(p_stats.get("compute_workgroups", 0)) != unique:
		errors.append("%s workgroups != unique poses" % p_label)
	if unique > _pose_capacity or unique <= 0:
		errors.append("%s unique pose count out of range: %d" % [p_label, unique])
	if int(p_stats.get("duplicate_pose_avoided", 0)) != _count - unique:
		errors.append("%s duplicate_avoided mismatch" % p_label)
	var key_count := _count_unique_state_keys(p_states)
	if unique != key_count:
		errors.append("%s grouped unique %d != independent state keys %d" % [p_label, unique, key_count])
	if p_is_exact and unique != p_expected_exact_count:
		errors.append("exact mode expected %d unique poses, got %d" % [p_expected_exact_count, unique])
	return errors


## Checks that quantised pose count respects the bucket capacity bound.
func _validate_quantized_bound(p_exact_stats: Dictionary, p_quant_stats: Dictionary) -> Array[String]:
	var errors: Array[String] = []
	var exact_unique := int(p_exact_stats.get("unique_poses", 0))
	var quant_unique := int(p_quant_stats.get("unique_poses", 0))
	if quant_unique > exact_unique:
		errors.append("quantised unique poses exceed exact unique poses")
	if _phase_buckets <= 0:
		if quant_unique != exact_unique:
			errors.append("buckets=0 must match exact unique pose count")
		return errors
	var group_slots := _phase_buckets
	if _scenario == "B":
		group_slots = _phase_buckets * _clip_indices.size()
	elif _scenario == "C":
		group_slots = 1
	elif _scenario == "D":
		group_slots = _phase_buckets * mini(MODEL_DEFS.size(), _count)
	var bound := mini(_count, group_slots)
	if quant_unique > bound:
		errors.append("quantised unique poses %d exceed bucket bound %d" % [quant_unique, bound])
	return errors


## Collects all assertions for one exact-vs-quantised sample.
func _collect_sample_errors(
	p_exact_stats: Dictionary,
	p_quant_stats: Dictionary,
	p_exact_states: Array[Dictionary],
	p_quant_states: Array[Dictionary],
	p_exact_readback: Dictionary,
	p_quant_readback: Dictionary,
	p_palette_result: Dictionary,
	p_image_result: Dictionary,
	p_mixed_result: Dictionary
) -> Array[String]:
	var expected_exact := 1 if _scenario == "C" else _count
	var errors := _validate_mode_stats(p_exact_stats, p_exact_states, "exact", expected_exact, true)
	errors.append_array(_validate_mode_stats(p_quant_stats, p_quant_states, "quantized", expected_exact, false))
	errors.append_array(_validate_quantized_bound(p_exact_stats, p_quant_stats))
	if not bool(p_exact_readback.get("ok", false)):
		errors.append("exact palette readback failed: %s" % str(p_exact_readback.get("reason", "unknown")))
	if not bool(p_quant_readback.get("ok", false)):
		errors.append("quantized palette readback failed: %s" % str(p_quant_readback.get("reason", "unknown")))
	if not bool(p_palette_result.get("ok", false)):
		errors.append("palette comparison failed: %s" % str(p_palette_result.get("reason", "unknown")))
	if not bool(p_image_result.get("valid", false)):
		errors.append("image comparison failed")
	for err in p_mixed_result.get("errors", []):
		errors.append(str(err))
	return errors


## Validates mixed-model/material sharing and distinct skeleton palettes for a
## quantised state snapshot (scenario D only).
func _validate_mixed_phase(p_states: Array[Dictionary], p_pose_ids: PackedInt32Array) -> Dictionary:
	var errors: Array[String] = []
	var key_to_pose := {}
	var key_to_materials := {}
	var cross_material_shared_groups := 0
	var by_state_no_skeleton := {}
	var distinct_pairs := 0
	for i in _characters.size():
		var char := _characters[i]
		var state := p_states[i]
		var pose_id := int(p_pose_ids[i])
		var skeleton_index := int(char["skeleton_index"])
		var material_index := int(char["material_index"])
		var time_key := int(round(float(state["time"]) * 1000000.0))
		var state_key := "%d|%d|%d|%.3f|%d|%d" % [
			int(state["clip_index"]), time_key, int(state["blend_state"]),
			float(state["speed"]), int(state["procedural"]), int(state["skeleton_index"]),
		]
		if key_to_pose.has(state_key):
			if int(key_to_pose[state_key]) != pose_id:
				errors.append("same skeleton/state produced different pose ids")
		else:
			key_to_pose[state_key] = pose_id
		if not key_to_materials.has(state_key):
			key_to_materials[state_key] = {}
		(key_to_materials[state_key] as Dictionary)[material_index] = true
		var cross_key := "%d|%d|%d|%.3f|%d" % [
			int(state["clip_index"]), time_key, int(state["blend_state"]),
			float(state["speed"]), int(state["procedural"]),
		]
		if not by_state_no_skeleton.has(cross_key):
			by_state_no_skeleton[cross_key] = {}
		(by_state_no_skeleton[cross_key] as Dictionary)[skeleton_index] = pose_id
	for state_key in key_to_materials.keys():
		if (key_to_materials[state_key] as Dictionary).size() > 1:
			cross_material_shared_groups += 1
	for cross_key in by_state_no_skeleton.keys():
		var entries: Dictionary = by_state_no_skeleton[cross_key]
		if entries.size() < 2:
			continue
		distinct_pairs += 1
		var pose_ids := {}
		for skeleton_index in entries.keys():
			pose_ids[int(entries[skeleton_index])] = true
		if pose_ids.size() != entries.size():
			errors.append("different skeleton reference poses shared a pose id")
	return {
		"errors": errors,
		"material_shared_groups": cross_material_shared_groups,
		"distinct_skeleton_state_groups": distinct_pairs,
	}


## Aggregates per-sample summaries into mean/min/max run metrics.
func _summarize_phase_samples(p_samples: Array[Dictionary]) -> Dictionary:
	var summary := {"sample_count": p_samples.size()}
	if p_samples.is_empty():
		return summary
	var numeric_keys := [
		"exact_unique_poses", "quantized_unique_poses", "unique_pose_reduction",
		"unique_pose_reduction_ratio", "exact_grouping_time_ms", "quantized_grouping_time_ms",
		"exact_assignment_time_ms", "quantized_assignment_time_ms",
		"phase_error_cycles_max", "phase_error_cycles_mean",
		"phase_error_seconds_max", "phase_error_seconds_mean",
		"distinct_clip_phase_buckets", "max_characters_per_bucket",
		"palette_max_matrix_element_error", "palette_max_bone_position_error",
		"palette_mean_matrix_element_error", "mask_iou", "mask_diff_pixels", "pixels_diff_gt16",
	]
	for key in numeric_keys:
		summary[key + "_mean"] = 0.0
		summary[key + "_min"] = INF
		summary[key + "_max"] = -INF
	var count := 0
	for sample in p_samples:
		count += 1
		for key in numeric_keys:
			var value := float(sample.get(key, 0.0))
			summary[key + "_mean"] = float(summary[key + "_mean"]) + value
			summary[key + "_min"] = minf(float(summary[key + "_min"]), value)
			summary[key + "_max"] = maxf(float(summary[key + "_max"]), value)
	for key in numeric_keys:
		summary[key + "_mean"] = float(summary[key + "_mean"]) / float(count)
	summary["max_phase_error_cycles"] = float(summary["phase_error_cycles_max_max"])
	summary["max_phase_error_seconds"] = float(summary["phase_error_seconds_max_max"])
	summary["min_mask_iou"] = float(summary["mask_iou_min"])
	summary["max_mask_diff_pixels"] = float(summary["mask_diff_pixels_max"])
	summary["max_palette_matrix_element_error"] = float(summary["palette_max_matrix_element_error_max"])
	summary["max_palette_bone_position_error"] = float(summary["palette_max_bone_position_error_max"])
	return summary


## Reads a UTF-8 text file and strips an optional leading BOM.
func _read_text_without_bom(p_path: String) -> String:
	var text := FileAccess.get_file_as_string(p_path)
	if text.length() > 0 and text.unicode_at(0) == 0xFEFF:
		text = text.substr(1)
	return text


## Records a fatal validation error and exits non-zero.
func _fail(p_message: String) -> void:
	if _failed:
		return
	_failed = true
	push_error(p_message)
	print("BONEVAT_M5_FAILED %s" % p_message)
	get_tree().quit(1)


## Detaches crowd/material resources, waits for render-thread cleanup and quits.
func _shutdown_and_quit(p_exit_code: int) -> void:
	for char in _characters:
		var root := (char as Dictionary).get("root", null) as Node3D
		if root != null and is_instance_valid(root):
			root.queue_free()
	for material in _materials:
		material.set_shader_parameter("palette_tex", null)
	_materials.clear()
	if _palette_view != null:
		_palette_view.texture_rd_rid = RID()
		_palette_view = null
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	_cleanup()
	get_tree().quit(p_exit_code)


## Frees all RD resources created by this harness and clears RID slots.
func _cleanup() -> void:
	if _rd == null:
		return
	var rids: Array[RID] = [
		_uniform_set, _compute_pipeline, _compute_shader, _sampler,
		_anim_texture, _palette_texture, _skeleton_info_buffer, _skeleton_ref_buffer,
		_parents_buffer, _inverse_bind_buffer, _clips_buffer, _poses_buffer,
	]
	for rid in rids:
		if rid.is_valid():
			_rd.free_rid(rid)
	_uniform_set = RID()
	_compute_pipeline = RID()
	_compute_shader = RID()
	_sampler = RID()
	_anim_texture = RID()
	_palette_texture = RID()
	_skeleton_info_buffer = RID()
	_skeleton_ref_buffer = RID()
	_parents_buffer = RID()
	_inverse_bind_buffer = RID()
	_clips_buffer = RID()
	_poses_buffer = RID()
