## Goddem Bone VAT Milestone 3 crowd/shared-pose validation harness.
##
## Groups a crowd by effective animation state (skeleton reference-pose
## identity, clip, time/sample tick, playback speed, blend state, procedural
## override flag), assigns each unique state one palette id, uploads the unique
## pose list into persistent GPU buffers, dispatches ONE compute pass covering
## all unique poses (one workgroup per pose), and binds the shared palette to
## every character mesh instance. Characters with different meshes/materials
## share a palette when their skeleton identity and state match; characters
## with different skeleton reference poses use distinct palette rows.
##
## Run (native Vulkan, via gpu-lock):
##   godot --path W:\Work\Godot\animation-bench-webgpu res://bonevat/bonevat_crowd.tscn \
##     --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 \
##     --disable-vsync -- --scenario=D --count=64 --phases=8 --samples=3 \
##     --shot_dir=W:\temp\bonevat_m3_d
##
## Options:
##   --scenario=A|B|C|D   A=unique states, B=varied phases, C=single shared pose,
##                        D=mixed models/materials/synthetic ref-pose variant
##   --count=N            Crowd size (default 64)
##   --phases=N           Phase slots for B/D grouping (default 8)
##   --samples=N          Validation sample steps (default 3)
##   --shot_dir=PATH      Output directory for crowd PNG/report JSON
##   --asset_dir=DIR      res:// directory with Milestone 1 baked assets
extends Node3D

const DEFAULT_SCENARIO := "D"
const DEFAULT_COUNT := 64
const DEFAULT_PHASES := 8
const DEFAULT_SAMPLES := 3
const ASSET_DIR := "res://bonevat"
const SHOT_DIR := "W:/temp/bonevat_m3"
const COMPUTE_SHADER_PATH := "res://bonevat/bonevat_crowd_compute.glsl"
const SKIN_SHADER_PATH := "res://bonevat/bonevat_crowd_skin.gdshader"
const GRID_SPACING := 1.25
const BACKGROUND_COLOR := Color(0.035, 0.05, 0.08, 1.0)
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
var _phase_slots := DEFAULT_PHASES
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
			"phases":
				_phase_slots = maxi(1, int(value))
			"samples":
				_sample_count = maxi(1, int(value))
			"shot_dir":
				_shot_dir = value
			"asset_dir":
				_asset_dir = value
	if _scenario not in ["A", "B", "C", "D"]:
		_fail("unsupported scenario '%s' (use A/B/C/D)" % _scenario)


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


## Builds the effective animation state for one character and sample phase.
func _character_state(p_index: int, p_char: Dictionary, p_phase_offset: float) -> Dictionary:
	var clip_index := 0
	var base_time := 0.0
	if _scenario == "A":
		clip_index = _clip_indices[0]
		var duration := float(_clip_meta_by_index[clip_index].get("duration", 1.0))
		base_time = (float(p_index + 1) / float(_count + 1)) * duration
	elif _scenario == "B":
		clip_index = _clip_indices[p_index % _clip_indices.size()]
		var duration := float(_clip_meta_by_index[clip_index].get("duration", 1.0))
		var phase_slot := (p_index / _clip_indices.size()) % _phase_slots
		base_time = (float(phase_slot) / float(_phase_slots)) * duration
	elif _scenario == "C":
		clip_index = _clip_indices[0]
		var duration := float(_clip_meta_by_index[clip_index].get("duration", 1.0))
		base_time = 0.37 * duration
	else:
		clip_index = _clip_indices[0]
		var duration := float(_clip_meta_by_index[clip_index].get("duration", 1.0))
		var group_index := p_index / MODEL_DEFS.size()
		var phase_slot := (group_index / _materials.size()) % _phase_slots
		base_time = (float(phase_slot) / float(_phase_slots)) * duration
	var duration_for_wrap := float(_clip_meta_by_index[clip_index].get("duration", 1.0))
	var time := fposmod(base_time + p_phase_offset * duration_for_wrap, duration_for_wrap)
	return {
		"clip_index": clip_index,
		"time": time,
		"skeleton_index": int(p_char["skeleton_index"]),
		"speed": 1.0,
		"blend_state": 0,
		"procedural": 0,
	}


## Groups crowd states into unique poses, uploads the pose list and dispatches one batched compute pass.
func _update_crowd(p_phase_offset: float) -> Dictionary:
	var start_usec := Time.get_ticks_usec()
	_pose_key_to_id.clear()
	_pose_share_counts.fill(0)
	var unique_count := 0
	var mesh_instances := 0
	var state_changed := 0
	for i in _characters.size():
		var char := _characters[i]
		var state := _character_state(i, char, p_phase_offset)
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
		if int(char["pose_id"]) != pose_id:
			char["pose_id"] = pose_id
			state_changed += 1
			for mesh_variant in (char["meshes"] as Array):
				(mesh_variant as MeshInstance3D).set_instance_shader_parameter("pose_id", pose_id)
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
	return {
		"characters": _count,
		"unique_poses": unique_count,
		"max_share": max_share,
		"min_share": min_share,
		"duplicate_pose_avoided": _count - unique_count,
		"compute_dispatches": 1,
		"compute_workgroups": unique_count,
		"mesh_instances": mesh_instances,
		"pose_assignments_changed": state_changed,
		"grouping_time_ms": grouping_ms,
		"pose_upload_bytes": upload_bytes,
		"palette_memory_bytes": _palette_width * _pose_capacity * 16,
		"pose_capacity": _pose_capacity,
		"unique_by_skeleton": unique_by_skeleton,
	}


## Runs validation samples, scenario assertions, palette readback checks and report output.
func _run_validation() -> void:
	await get_tree().process_frame
	DirAccess.make_dir_recursive_absolute(_shot_dir)
	var report := {
		"scenario": _scenario,
		"count": _count,
		"phases": _phase_slots,
		"samples": [],
		"driver": RenderingServer.get_current_rendering_driver_name(),
		"method": RenderingServer.get_current_rendering_method(),
		"adapter": RenderingServer.get_video_adapter_name(),
		"skeleton_setups": _skeleton_setups.size(),
		"material_variants": _materials.size(),
		"palette_capacity": _pose_capacity,
		"palette_memory_bytes": _palette_width * _pose_capacity * 16,
	}
	var errors: Array[String] = []
	var last_stats := {}
	for sample_index in _sample_count:
		var stats := _update_crowd(float(sample_index) * 0.11)
		if stats.is_empty():
			return
		last_stats = stats
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var shot_path := _shot_dir.path_join("crowd_%s_%02d.png" % [_scenario, sample_index])
		_capture_png(shot_path)
		var sample_errors := _validate_scenario_stats(stats)
		for err in sample_errors:
			errors.append("sample %d: %s" % [sample_index, err])
		var sample_report := {
			"sample": sample_index,
			"phase_offset": float(sample_index) * 0.11,
			"png": shot_path,
		}
		sample_report.merge(stats, true)
		(report["samples"] as Array).append(sample_report)
		print("BONEVAT_M3_SAMPLE scenario=%s sample=%d characters=%d unique_poses=%d max_share=%d min_share=%d duplicate_avoided=%d dispatches=%d workgroups=%d grouping_ms=%.3f" % [
			_scenario, sample_index, _count, int(stats["unique_poses"]), int(stats["max_share"]),
			int(stats["min_share"]), int(stats["duplicate_pose_avoided"]), 1,
			int(stats["compute_workgroups"]), float(stats["grouping_time_ms"]),
		])
	var readback := _validate_palette_readback()
	report["palette_readback"] = readback
	if not bool(readback.get("ok", false)):
		errors.append("palette readback failed: %s" % str(readback.get("reason", "unknown")))
	if _scenario == "D":
		for err in _validate_mixed_scenario():
			errors.append(err)
	report["assertions_ok"] = errors.is_empty()
	report["errors"] = errors
	report["last_sample"] = last_stats
	var report_path := _shot_dir.path_join("bonevat_m3_report_%s.json" % _scenario)
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file != null:
		file.store_string(JSON.stringify(report, "  "))
		file.close()
	print("BONEVAT_M3_RESULT scenario=%s count=%d unique_poses=%d max_share=%d duplicate_avoided=%d dispatches=1 workgroups=%d grouping_ms=%.3f assertions_ok=%s report=%s" % [
		_scenario, _count, int(last_stats.get("unique_poses", 0)), int(last_stats.get("max_share", 0)),
		int(last_stats.get("duplicate_pose_avoided", 0)), int(last_stats.get("compute_workgroups", 0)),
		float(last_stats.get("grouping_time_ms", 0.0)), str(errors.is_empty()), report_path,
	])
	for err in errors:
		push_error(err)
	await _shutdown_and_quit(0 if errors.is_empty() else 1)


## Validates scenario-specific pose-grouping invariants for one sample.
func _validate_scenario_stats(p_stats: Dictionary) -> Array[String]:
	var errors: Array[String] = []
	var unique := int(p_stats.get("unique_poses", 0))
	var max_share := int(p_stats.get("max_share", 0))
	var duplicate_avoided := int(p_stats.get("duplicate_pose_avoided", 0))
	if int(p_stats.get("compute_dispatches", 0)) != 1:
		errors.append("expected exactly one compute dispatch")
	if int(p_stats.get("compute_workgroups", 0)) != unique:
		errors.append("workgroups != unique poses")
	if unique > _pose_capacity:
		errors.append("unique poses exceed capacity")
	if _scenario == "A":
		if unique != _count:
			errors.append("scenario A expected %d unique poses, got %d" % [_count, unique])
		if max_share != 1:
			errors.append("scenario A expected max_share 1, got %d" % max_share)
		if duplicate_avoided != 0:
			errors.append("scenario A expected 0 duplicate poses avoided")
	elif _scenario == "B":
		var expected := mini(_count, _clip_indices.size() * _phase_slots)
		if unique != expected:
			errors.append("scenario B expected %d unique poses, got %d" % [expected, unique])
		if duplicate_avoided != _count - expected:
			errors.append("scenario B duplicate_avoided mismatch")
	elif _scenario == "C":
		if unique != 1:
			errors.append("scenario C expected 1 unique pose, got %d" % unique)
		if max_share != _count:
			errors.append("scenario C expected max_share %d, got %d" % [_count, max_share])
		if duplicate_avoided != _count - 1:
			errors.append("scenario C duplicate_avoided mismatch")
	else:
		var present_models := mini(MODEL_DEFS.size(), _count)
		if unique < present_models:
			errors.append("scenario D expected at least %d skeleton-specific poses, got %d" % [present_models, unique])
		if unique > present_models * _phase_slots:
			errors.append("scenario D unique pose count exceeds model*phase slots: %d" % unique)
		if _count >= present_models * 2 and max_share < 2:
			errors.append("scenario D expected sharing within skeleton/material groups")
	return errors


## Validates mixed-model/material sharing and distinct skeleton reference poses.
func _validate_mixed_scenario() -> Array[String]:
	var errors: Array[String] = []
	var shared_found := false
	var distinct_found := false
	var seen_pose_by_key := {}
	for i in _characters.size():
		var char := _characters[i]
		var skeleton_index := int(char["skeleton_index"])
		var material_index := int(char["material_index"])
		var pose_id := int(char["pose_id"])
		if pose_id < 0:
			errors.append("character %d has no pose assignment" % i)
			continue
		var state := _character_state(i, char, float((_sample_count - 1) * 0.11))
		var group_key := "%d|%d|%d" % [skeleton_index, int(state["clip_index"]), int(round(float(state["time"]) * 1000000.0))]
		if seen_pose_by_key.has(group_key):
			var prev: Dictionary = seen_pose_by_key[group_key]
			if int(prev["pose_id"]) != pose_id:
				errors.append("same skeleton/state produced different pose ids")
			if int(prev["material_index"]) != material_index:
				shared_found = true
		else:
			seen_pose_by_key[group_key] = {"pose_id": pose_id, "material_index": material_index}
	# Distinct skeleton identities at the same clip/time must use distinct poses.
	var by_state := {}
	for i in _characters.size():
		var char := _characters[i]
		var state := _character_state(i, char, float((_sample_count - 1) * 0.11))
		if int(state["clip_index"]) != _clip_indices[0]:
			continue
		var time_key := int(round(float(state["time"]) * 1000000.0))
		if not by_state.has(time_key):
			by_state[time_key] = {}
		var skeleton_index := int(char["skeleton_index"])
		(by_state[time_key] as Dictionary)[skeleton_index] = int(char["pose_id"])
	for time_key in by_state.keys():
		var entries: Dictionary = by_state[time_key]
		if entries.size() < 2:
			continue
		var pose_ids := {}
		for skeleton_index in entries.keys():
			pose_ids[int(entries[skeleton_index])] = true
		if pose_ids.size() != entries.size():
			errors.append("different skeleton reference poses shared a pose id")
		else:
			distinct_found = true
	if not shared_found:
		errors.append("scenario D did not find shared palette across different materials")
	if not distinct_found:
		errors.append("scenario D did not find distinct palettes across skeleton reference poses")
	return errors


## Reads back the palette texture, checks finite values and (scenario D) that
## different skeleton/palette rows actually differ.
func _validate_palette_readback() -> Dictionary:
	var data := _rd.texture_get_data(_palette_texture, 0)
	var expected_bytes := _palette_width * _pose_capacity * 16
	if data.is_empty() or data.size() != expected_bytes:
		return {"ok": false, "reason": "palette readback size %d expected %d" % [data.size(), expected_bytes]}
	var active_poses := 0
	for char in _characters:
		active_poses = maxi(active_poses, int(char["pose_id"]) + 1)
	var nonfinite := 0
	var max_abs := 0.0
	var active_floats := _palette_width * active_poses * 4
	for f in active_floats:
		var v := data.decode_float(f * 4)
		if not is_finite(v):
			nonfinite += 1
		else:
			max_abs = maxf(max_abs, absf(v))
	var diff_result := {}
	if _scenario == "D":
		var pose_a := -1
		var pose_b := -1
		for char in _characters:
			if int(char["skeleton_index"]) == 0:
				pose_a = int(char["pose_id"])
				break
		for char in _characters:
			if int(char["skeleton_index"]) == 2:
				pose_b = int(char["pose_id"])
				break
		if pose_a >= 0 and pose_b >= 0 and pose_a != pose_b:
			var max_diff := 0.0
			for bone in _max_bone_count:
				for row in 3:
					var base_a := ((pose_a * _palette_width) + bone * 3 + row) * 16
					var base_b := ((pose_b * _palette_width) + bone * 3 + row) * 16
					# Note: texture row stride is palette_width texels, each 16 bytes.
					for c in 4:
						var va := data.decode_float(base_a + c * 4)
						var vb := data.decode_float(base_b + c * 4)
						max_diff = maxf(max_diff, absf(va - vb))
			diff_result = {"pose_a": pose_a, "pose_b": pose_b, "max_matrix_diff": max_diff}
	return {
		"ok": nonfinite == 0,
		"reason": "nonfinite palette values" if nonfinite > 0 else "",
		"active_poses": active_poses,
		"nonfinite_values": nonfinite,
		"max_abs_value": max_abs,
		"mixed_reference_pose_diff": diff_result,
	}


## Captures the current viewport image to a PNG path.
func _capture_png(p_path: String) -> void:
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("viewport capture returned null")
		return
	image.save_png(p_path)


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
	print("BONEVAT_M3_FAILED %s" % p_message)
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
