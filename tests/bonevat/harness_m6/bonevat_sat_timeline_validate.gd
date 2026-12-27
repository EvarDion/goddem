## Goddem Bone VAT Milestone 6 SAT timeline integration harness.
##
## Drives a Bone VAT character palette reconstruction and a temporal SAT SDF
## shadow quad from the SAME shared animation state (clip, local time, duration,
## playback speed, looping flag, normalized phase, blend state, procedural flag),
## matching the C# BoneVatAnimationState/BoneVatAnimationTimeline API. The
## skeleton is posed from the shared state through the Milestone 2 compute
## palette and vertex-skinning shaders; the SAT shadow shader receives the same
## normalized phase and interpolates adjacent temporal SDF samples within one
## fixed yaw/elevation row. Each sample compares GPU-rendered linear SDF
## interpolation against a ground-truth actual-pose SDF frame and against the
## nearest-lower-frame baseline, saving shadow-only and combined captures.
##
## Run (native Vulkan, via gpu-lock):
##   godot --path W:\Work\Godot\animation-bench-webgpu \
##     res://bonevat/bonevat_sat_timeline_validate.tscn \
##     --rendering-method forward_plus --rendering-driver vulkan \
##     --resolution 1280x720 --disable-vsync -- \
##     --clip=Walk --samples=8 --row=4 --shot_dir=W:\temp\bonevat_m6
##
## Options:
##   --clip=Walk                Clip in the Bone VAT asset (Walk asset pre-baked)
##   --samples=N                Intermediate midpoint samples to compare (default 4)
##   --row=N                    SAT row (band*orientations+orientation); -1 auto
##                              selects highest-elevation band, orientation 0
##   --shot_dir=PATH            Output directory for PNG captures/report JSON
##   --asset_dir=DIR            res:// directory with Bone VAT assets
##   --sat_dir=DIR              res:// directory with temporal/actual SDF assets
##   --prefix=STEM              Temporal atlas metadata/PNG stem
##   --actual_prefix=STEM       Actual-pose atlas metadata/PNG stem
##   --model=PATH               res:// path to source GLB character
extends Node3D

const DEFAULT_CLIP := "Walk"
const DEFAULT_SAMPLES := 4
const ASSET_DIR := "res://bonevat"
const SAT_DIR := "res://bonevat/sat_m6"
const SHOT_DIR := "W:/temp/bonevat_m6"
const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const DEFAULT_PREFIX := "human-priest_Walk_temporal16"
const DEFAULT_ACTUAL_PREFIX := "human-priest_Walk_actual16"
const COMPUTE_SHADER_PATH := "res://bonevat/bonevat_palette_compute.glsl"
const VERTEX_SHADER_PATH := "res://bonevat/bonevat_vertex_skin.gdshader"
const SAT_SHADER_PATH := "res://bonevat/bonevat_sat_shadow.gdshader"
const CHARACTER_ALBEDO := Color(0.76, 0.78, 0.82, 1.0)
const GROUND_COLOR := Color(0.52, 0.55, 0.58, 1.0)
const BACKGROUND_COLOR := Color(0.035, 0.05, 0.08, 1.0)
const FOREGROUND_THRESHOLD := 6
const PIXEL_DIFF_REPORT_THRESHOLD := 16
const SHADOW_QUAD_Y := 0.02

var _clip_name := DEFAULT_CLIP
var _sample_count := DEFAULT_SAMPLES
var _shadow_row := -1
var _shot_dir := SHOT_DIR
var _asset_dir := ASSET_DIR
var _sat_dir := SAT_DIR
var _temporal_prefix := DEFAULT_PREFIX
var _actual_prefix := DEFAULT_ACTUAL_PREFIX
var _model_path := MODEL_PATH
var _failed := false

# RenderingDevice / Bone VAT palette resources (same layout as Milestone 2).
var _rd: RenderingDevice
var _compute_shader: RID
var _compute_pipeline: RID
var _uniform_set: RID
var _sampler: RID
var _anim_texture: RID
var _palette_texture: RID
var _palette_view: Texture2DRD
var _skeleton_buffer: RID
var _parents_buffer: RID
var _inverse_bind_buffer: RID
var _clips_buffer: RID
var _poses_buffer: RID
var _vat_material: ShaderMaterial
var _character: Dictionary = {}

# Loaded Bone VAT / SAT metadata and CPU-readable shadow atlas textures.
var _skeleton_meta: Dictionary = {}
var _animation_meta: Dictionary = {}
var _anim_image_data: PackedByteArray
var _bone_count := 0
var _clip_index := 0
var _clip_meta: Dictionary = {}
var _palette_width := 0
var _temporal_meta: Dictionary = {}
var _actual_meta: Dictionary = {}
var _temporal_texture: ImageTexture
var _actual_texture: ImageTexture
var _sat_band := 0
var _sat_orientation := 0
var _sat_radius := 1.0
var _ground: MeshInstance3D
var _shadow_material: ShaderMaterial
var _shadow_node: MeshInstance3D

# Shared animation state (mirrors C# twodog.bonevat.BoneVatAnimationState).
var _state_clip := ""
var _state_time := 0.0
var _state_duration := 1.0
var _state_playback_speed := 1.0
var _state_looping := true
var _state_blend_state := 0
var _state_procedural := false


## Entry point: parse options, build scene/characters/RD/SAT resources, validate.
func _ready() -> void:
	_parse_options()
	_setup_environment()
	if not _load_assets():
		_fail("failed to load Bone VAT/SAT assets")
		return
	if not _setup_rendering_device():
		return
	if not _setup_character():
		return
	if not _setup_sat_shadow():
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
			"clip":
				_clip_name = value
			"samples":
				_sample_count = maxi(1, int(value))
			"row":
				_shadow_row = int(value)
			"shot_dir":
				_shot_dir = value
			"asset_dir":
				_asset_dir = value
			"sat_dir":
				_sat_dir = value
			"prefix":
				_temporal_prefix = value
			"actual_prefix":
				_actual_prefix = value
			"model":
				_model_path = value


## Builds the background, camera and flat ground receiving the SAT shadow prototype.
func _setup_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = BACKGROUND_COLOR
	world_env.environment = env
	add_child(world_env)

	var camera := Camera3D.new()
	camera.fov = 38.0
	add_child(camera)
	camera.look_at_from_position(Vector3(2.7, 2.7, 4.8), Vector3(0.0, 0.55, 0.0), Vector3.UP)
	camera.current = true

	_ground = MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(12.0, 12.0)
	_ground.mesh = plane
	var ground_material := StandardMaterial3D.new()
	ground_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	ground_material.albedo_color = GROUND_COLOR
	_ground.material_override = ground_material
	_ground.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(_ground)


## Loads Bone VAT animation/skeleton data and temporal/actual SAT SDF metadata/PNGs.
func _load_assets() -> bool:
	if not _load_bonevat_assets():
		return false
	return _load_sat_assets()


## Loads and validates the Milestone 1 animation metadata, skeleton and DDS.
func _load_bonevat_assets() -> bool:
	var meta_path := _asset_dir.path_join("human-priest_all.bvat.json")
	var skeleton_path := _asset_dir.path_join("human-priest_all.skeleton.json")
	if not FileAccess.file_exists(meta_path) or not FileAccess.file_exists(skeleton_path):
		push_error("missing Bone VAT metadata: %s / %s" % [meta_path, skeleton_path])
		return false
	var parsed_meta = JSON.parse_string(FileAccess.get_file_as_string(meta_path))
	var parsed_skeleton = JSON.parse_string(FileAccess.get_file_as_string(skeleton_path))
	if parsed_meta is Dictionary:
		_animation_meta = parsed_meta
	if parsed_skeleton is Dictionary:
		_skeleton_meta = parsed_skeleton
	if _animation_meta.is_empty() or _skeleton_meta.is_empty():
		push_error("invalid Bone VAT JSON metadata")
		return false
	if str(_animation_meta.get("skeleton_signature", "")) != str(_skeleton_meta.get("compatibility_signature", "")):
		push_error("Bone VAT skeleton signature mismatch")
		return false
	var bones: Array = _skeleton_meta.get("bones", [])
	_bone_count = bones.size()
	if _bone_count <= 0 or _bone_count > 64:
		push_error("unsupported Bone VAT bone count %d" % _bone_count)
		return false
	var clips: Array = _animation_meta.get("clips", [])
	for i in clips.size():
		if str((clips[i] as Dictionary).get("name", "")) == _clip_name:
			_clip_index = i
			_clip_meta = clips[i] as Dictionary
			break
	if _clip_meta.is_empty():
		push_error("clip '%s' not found in Bone VAT asset" % _clip_name)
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
	var width := int(_animation_meta.get("width", 0))
	var height := int(_animation_meta.get("height", 0))
	if image.get_width() != width or image.get_height() != height:
		push_error("Bone VAT DDS size mismatch")
		return false
	_anim_image_data = image.get_data()
	_state_clip = _clip_name
	_state_duration = float(_clip_meta.get("duration", 1.0))
	_state_looping = bool(_clip_meta.get("looping", true))
	_state_time = 0.0
	_state_playback_speed = 1.0
	_state_blend_state = 0
	_state_procedural = false
	return true


## Loads temporal and actual-pose SAT SDF metadata and PNG textures.
func _load_sat_assets() -> bool:
	var temporal_json := _sat_dir.path_join(_temporal_prefix + ".json")
	var actual_json := _sat_dir.path_join(_actual_prefix + ".json")
	var temporal_png := _sat_dir.path_join(_temporal_prefix + ".png")
	var actual_png := _sat_dir.path_join(_actual_prefix + ".png")
	for path in [temporal_json, actual_json, temporal_png, actual_png]:
		if not FileAccess.file_exists(path):
			push_error("missing M6 SAT asset: %s" % path)
			return false
	var parsed_temporal = JSON.parse_string(FileAccess.get_file_as_string(temporal_json))
	var parsed_actual = JSON.parse_string(FileAccess.get_file_as_string(actual_json))
	if not (parsed_temporal is Dictionary) or not (parsed_actual is Dictionary):
		push_error("invalid M6 SAT SDF metadata JSON")
		return false
	_temporal_meta = parsed_temporal
	_actual_meta = parsed_actual
	if not _validate_sat_metadata_pair():
		return false
	_temporal_texture = _load_sat_png_texture(temporal_png, _temporal_meta)
	if _temporal_texture == null:
		return false
	_actual_texture = _load_sat_png_texture(actual_png, _actual_meta)
	if _actual_texture == null:
		return false
	var bands: Array = _temporal_meta.get("bands", [])
	var orientations := int(_temporal_meta.get("orientations", 0))
	if _shadow_row < 0:
		_shadow_row = (bands.size() - 1) * orientations
	var rows := int(_temporal_meta.get("rows", 0))
	if _shadow_row < 0 or _shadow_row >= rows or bands.is_empty():
		push_error("SAT row %d out of range (rows=%d)" % [_shadow_row, rows])
		return false
	_sat_band = _shadow_row / orientations
	_sat_orientation = _shadow_row % orientations
	_sat_radius = float((bands[_sat_band] as Dictionary).get("radius", 1.0))
	if _sat_radius <= 0.0:
		push_error("invalid SAT band radius %f" % _sat_radius)
		return false
	return true


## Validates temporal/actual metadata compatibility and shared timeline fields.
func _validate_sat_metadata_pair() -> bool:
	for meta in [_temporal_meta, _actual_meta]:
		if str(meta.get("format", "")) != "bvat_temporal_sdf_v1":
			push_error("unsupported M6 SAT format: %s" % str(meta.get("format", "")))
			return false
		if str(meta.get("layout", "")) != "temporal_grid_v1":
			push_error("unsupported M6 SAT layout: %s" % str(meta.get("layout", "")))
			return false
	if str(_temporal_meta.get("kind", "")) != "temporal":
		push_error("temporal atlas metadata kind mismatch")
		return false
	if str(_actual_meta.get("kind", "")) != "actual":
		push_error("actual atlas metadata kind mismatch")
		return false
	var keys := ["clip", "duration", "looping", "frames", "orientations", "tile", "pixel_range",
		"atlas_w", "atlas_h", "rows"]
	for key in keys:
		if str(_temporal_meta.get(key, "")) != str(_actual_meta.get(key, "")):
			push_error("temporal/actual metadata mismatch for %s" % key)
			return false
	if str(_temporal_meta.get("clip", "")) != _clip_name:
		push_error("SAT clip '%s' does not match Bone VAT clip '%s'" % [str(_temporal_meta.get("clip", "")), _clip_name])
		return false
	if bool(_temporal_meta.get("looping", true)) != _state_looping:
		push_error("SAT looping flag does not match Bone VAT clip timeline")
		return false
	var duration := float(_temporal_meta.get("duration", 0.0))
	if absf(duration - _state_duration) > 0.0001:
		push_error("SAT duration %.6f does not match Bone VAT duration %.6f" % [duration, _state_duration])
		return false
	return true


## Loads an 8-bit atlas PNG into an RGBA8 ImageTexture matching metadata dimensions.
func _load_sat_png_texture(p_path: String, p_meta: Dictionary) -> ImageTexture:
	var bytes := FileAccess.get_file_as_bytes(p_path)
	var image := Image.new()
	var err := image.load_png_from_buffer(bytes)
	if err != OK:
		push_error("failed to load SAT SDF PNG %s: %s" % [p_path, error_string(err)])
		return null
	var width := int(p_meta.get("atlas_w", 0))
	var height := int(p_meta.get("atlas_h", 0))
	if image.get_width() != width or image.get_height() != height:
		push_error("SAT SDF PNG size mismatch for %s" % p_path)
		return null
	if image.get_format() != Image.FORMAT_RGBA8:
		image.convert(Image.FORMAT_RGBA8)
	return ImageTexture.create_from_image(image)


## Creates the RD compute pipeline, textures, skeleton/clip buffers and skin material.
func _setup_rendering_device() -> bool:
	_rd = RenderingServer.get_rendering_device()
	if _rd == null:
		_fail("no RenderingDevice (Forward+/Vulkan or WebGPU required)")
		return false
	var source := RDShaderSource.new()
	source.source_compute = _read_text_without_bom(COMPUTE_SHADER_PATH)
	var spirv := _rd.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		_fail("Bone VAT compute shader compile error: %s" % (spirv.compile_error_compute if spirv != null else "null"))
		return false
	_compute_shader = _rd.shader_create_from_spirv(spirv, "bonevat_m6_palette")
	if not _compute_shader.is_valid():
		_fail("failed to create Bone VAT compute shader")
		return false
	_compute_pipeline = _rd.compute_pipeline_create(_compute_shader)
	if not _compute_pipeline.is_valid():
		_fail("failed to create Bone VAT compute pipeline")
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
		_fail("failed to create Bone VAT animation RD texture")
		return false
	if not _create_skeleton_buffers():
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
	_append_buffer_uniform(uniforms, 1, _skeleton_buffer)
	_append_buffer_uniform(uniforms, 2, _parents_buffer)
	_append_buffer_uniform(uniforms, 3, _inverse_bind_buffer)
	_append_buffer_uniform(uniforms, 4, _clips_buffer)
	_append_buffer_uniform(uniforms, 5, _poses_buffer)
	var palette_uniform := RDUniform.new()
	palette_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	palette_uniform.binding = 6
	palette_uniform.add_id(_palette_texture)
	uniforms.append(palette_uniform)
	_uniform_set = _rd.uniform_set_create(uniforms, _compute_shader, 0)
	if not _uniform_set.is_valid():
		_fail("failed to create Bone VAT compute uniform set")
		return false

	var spatial_shader := load(VERTEX_SHADER_PATH) as Shader
	if spatial_shader == null:
		_fail("failed to load Bone VAT spatial shader")
		return false
	_vat_material = ShaderMaterial.new()
	_vat_material.shader = spatial_shader
	_vat_material.set_shader_parameter("palette_tex", _palette_view)
	_vat_material.set_shader_parameter("albedo", CHARACTER_ALBEDO)
	return true


## Uploads rest poses, parents, inverse binds and clip descriptors to storage buffers.
func _create_skeleton_buffers() -> bool:
	var bones: Array = _skeleton_meta.get("bones", [])
	var skeleton_floats := PackedFloat32Array()
	skeleton_floats.resize(_bone_count * 12)
	var parents := PackedInt32Array()
	parents.resize(_bone_count)
	var inverse_bind := PackedFloat32Array()
	inverse_bind.resize(_bone_count * 16)
	for b in _bone_count:
		var bone := bones[b] as Dictionary
		var rp: Array = bone.get("rest_position", [0.0, 0.0, 0.0])
		var rr: Array = bone.get("rest_rotation", [0.0, 0.0, 0.0, 1.0])
		var rs: Array = bone.get("rest_scale", [1.0, 1.0, 1.0])
		var base := b * 12
		skeleton_floats[base + 0] = float(rp[0])
		skeleton_floats[base + 1] = float(rp[1])
		skeleton_floats[base + 2] = float(rp[2])
		skeleton_floats[base + 3] = 0.0
		for k in 4:
			skeleton_floats[base + 4 + k] = float(rr[k])
		skeleton_floats[base + 8] = float(rs[0])
		skeleton_floats[base + 9] = float(rs[1])
		skeleton_floats[base + 10] = float(rs[2])
		skeleton_floats[base + 11] = 0.0
		parents[b] = int(bone.get("parent", -1))
		var ib: Array = bone.get("inverse_bind", [])
		for k in 16:
			inverse_bind[b * 16 + k] = float(ib[k])

	var clips_bytes := PackedByteArray()
	var clips: Array = _animation_meta.get("clips", [])
	clips_bytes.resize(clips.size() * 16)
	for i in clips.size():
		var clip := clips[i] as Dictionary
		var offset := i * 16
		clips_bytes.encode_u32(offset + 0, int(clip.get("row_offset", 0)))
		clips_bytes.encode_u32(offset + 4, int(clip.get("frame_count", 0)))
		clips_bytes.encode_u32(offset + 8, 1 if bool(clip.get("looping", true)) else 0)
		clips_bytes.encode_u32(offset + 12, _bone_count)

	_skeleton_buffer = _rd.storage_buffer_create(skeleton_floats.size() * 4, skeleton_floats.to_byte_array())
	_parents_buffer = _rd.storage_buffer_create(parents.size() * 4, parents.to_byte_array())
	_inverse_bind_buffer = _rd.storage_buffer_create(inverse_bind.size() * 4, inverse_bind.to_byte_array())
	_clips_buffer = _rd.storage_buffer_create(clips_bytes.size(), clips_bytes)
	var pose_zero := PackedByteArray()
	pose_zero.resize(16)
	_poses_buffer = _rd.storage_buffer_create(16, pose_zero)
	return _validate_buffers([_skeleton_buffer, _parents_buffer, _inverse_bind_buffer, _clips_buffer, _poses_buffer])


## Creates the RGBA32F palette storage/sampling texture and its Texture2DRD wrapper.
func _create_palette_texture() -> bool:
	_palette_width = _bone_count * 3
	var format := RDTextureFormat.new()
	format.width = _palette_width
	format.height = 1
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
		_fail("failed to create Bone VAT palette texture")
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


## Returns true when every supplied RID is valid.
func _validate_buffers(p_buffers: Array[RID]) -> bool:
	for rid in p_buffers:
		if not rid.is_valid():
			_fail("failed to create Bone VAT RD buffer")
			return false
	return true


## Instantiates the VAT-skinned character and hides non-skinned attachment props.
func _setup_character() -> bool:
	var scene := load(_model_path) as PackedScene
	if scene == null:
		_fail("failed to load model scene %s" % _model_path)
		return false
	var root := scene.instantiate() as Node3D
	if root == null:
		_fail("model scene root is not Node3D")
		return false
	add_child(root)
	var meshes: Array[MeshInstance3D] = []
	_collect_skinned_meshes(root, meshes)
	if meshes.is_empty():
		_fail("model has no skinned meshes: %s" % _model_path)
		return false
	for mesh_instance in meshes:
		mesh_instance.skin = null
		mesh_instance.skeleton = NodePath("")
		mesh_instance.material_override = _vat_material
		mesh_instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		mesh_instance.set_instance_shader_parameter("pose_id", 0)
	root.visible = false
	_character = {"root": root, "meshes": meshes}
	return true


## Recursively collects skinned meshes and hides non-skinned props.
func _collect_skinned_meshes(p_node: Node, r_meshes: Array[MeshInstance3D]) -> void:
	if p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null and mesh_instance.skin != null:
			r_meshes.append(mesh_instance)
		else:
			mesh_instance.visible = false
	for child in p_node.get_children():
		_collect_skinned_meshes(child, r_meshes)


## Creates the temporal SAT shadow quad and material for the selected row.
func _setup_sat_shadow() -> bool:
	var shader := load(SAT_SHADER_PATH) as Shader
	if shader == null:
		_fail("failed to load SAT temporal shadow shader")
		return false
	var half := _sat_radius
	var vertices := PackedVector3Array([
		Vector3(-half, 0.0, -half),
		Vector3(half, 0.0, -half),
		Vector3(half, 0.0, half),
		Vector3(-half, 0.0, half),
	])
	var uvs := PackedVector2Array([
		Vector2(0.0, 0.0),
		Vector2(1.0, 0.0),
		Vector2(1.0, 1.0),
		Vector2(0.0, 1.0),
	])
	var indices := PackedInt32Array([0, 2, 1, 0, 3, 2])
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	_shadow_material = ShaderMaterial.new()
	_shadow_material.shader = shader
	_shadow_material.set_shader_parameter("atlas", _temporal_texture)
	_shadow_material.set_shader_parameter("atlas_size", Vector2(float(_temporal_meta["atlas_w"]), float(_temporal_meta["atlas_h"])))
	_shadow_material.set_shader_parameter("tile_px", int(_temporal_meta["tile"]))
	_shadow_material.set_shader_parameter("frame_count", int(_temporal_meta["frames"]))
	_shadow_material.set_shader_parameter("row_index", _shadow_row)
	_shadow_material.set_shader_parameter("sample_mode", 0)
	_shadow_material.set_shader_parameter("fixed_frame", 0)
	_shadow_material.set_shader_parameter("looping", 1 if _state_looping else 0)
	_shadow_material.set_shader_parameter("timeline_phase", 0.0)
	_shadow_material.set_shader_parameter("pixel_range", float(_temporal_meta["pixel_range"]))
	_shadow_material.set_shader_parameter("opacity", 0.85)
	_shadow_node = MeshInstance3D.new()
	_shadow_node.mesh = mesh
	_shadow_node.material_override = _shadow_material
	_shadow_node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_shadow_node.position = Vector3(0.0, SHADOW_QUAD_Y, 0.0)
	_shadow_node.visible = false
	add_child(_shadow_node)
	return true


## Sets the shared animation state's local time from a normalized phase.
func _state_set_phase(p_phase: float) -> void:
	var normalized := fposmod(p_phase, 1.0) if _state_looping else clampf(p_phase, 0.0, 1.0)
	_state_time = normalized * _state_duration


## Returns the shared state's normalized timeline phase.
func _state_phase() -> float:
	if _state_duration <= 0.0:
		return 0.0
	var normalized := _state_time / _state_duration
	return fposmod(normalized, 1.0) if _state_looping else clampf(normalized, 0.0, 1.0)


## Advances the shared state by wall-clock delta (same semantics as C# Advance).
func _state_advance(p_delta_seconds: float) -> void:
	var next_time := _state_time + p_delta_seconds * _state_playback_speed
	if _state_looping:
		_state_time = fposmod(next_time, _state_duration)
	else:
		_state_time = clampf(next_time, 0.0, _state_duration)


## Self-checks GDScript shared-state advance/phase/sample helpers against the
## C# BoneVatAnimationTimeline conventions before running visual captures.
func _validate_shared_timeline_helpers() -> Array[String]:
	var errors: Array[String] = []
	var saved_time := _state_time
	_state_set_phase(0.0)
	_state_advance(0.25 * _state_duration)
	if absf(_state_phase() - 0.25) > 0.00001:
		errors.append("phase after 0.25 duration advance was %.6f" % _state_phase())
	if _state_looping:
		_state_set_phase(0.99)
		_state_advance(0.02 * _state_duration)
		if absf(_state_phase() - 0.01) > 0.00001:
			errors.append("looping advance wrap produced phase %.6f" % _state_phase())
	_state_set_phase(0.75)
	var mapping := _compute_timeline_sample(16)
	if int(mapping["index0"]) != 12 or int(mapping["index1"]) != 13 or absf(float(mapping["alpha"])) > 0.00001:
		errors.append("timeline mapping at phase 0.75/16 samples was %s" % str(mapping))
	_state_time = saved_time
	return errors


## Maps the shared state to temporal sample indices/alpha (C# ComputeSample parity).
func _compute_timeline_sample(p_sample_count: int) -> Dictionary:
	var phase := _state_phase()
	var index0 := 0
	var index1 := 0
	var alpha := 0.0
	if _state_looping:
		var scaled := phase * float(p_sample_count)
		var floor_scaled := floorf(scaled)
		index0 = posmod(int(floor_scaled), p_sample_count)
		index1 = (index0 + 1) % p_sample_count
		alpha = scaled - floor_scaled
	else:
		var scaled := phase * float(p_sample_count - 1)
		var floor_scaled := floorf(scaled)
		index0 = clampi(int(floor_scaled), 0, p_sample_count - 1)
		index1 = mini(index0 + 1, p_sample_count - 1)
		alpha = 0.0 if index0 == p_sample_count - 1 else scaled - floor_scaled
	return {
		"clip": _state_clip,
		"phase": phase,
		"time": _state_time,
		"index0": index0,
		"index1": index1,
		"alpha": alpha,
		"sample_count": p_sample_count,
	}


## Updates the single active Bone VAT pose buffer and dispatches one workgroup.
func _dispatch_pose(p_clip_index: int, p_time: float) -> void:
	var pose_bytes := PackedByteArray()
	pose_bytes.resize(16)
	pose_bytes.encode_u32(0, p_clip_index)
	pose_bytes.encode_float(4, p_time)
	pose_bytes.encode_float(8, float(_animation_meta.get("sample_rate", 30.0)))
	pose_bytes.encode_u32(12, 0)
	_rd.buffer_update(_poses_buffer, 0, 16, pose_bytes)
	var list := _rd.compute_list_begin()
	_rd.compute_list_bind_compute_pipeline(list, _compute_pipeline)
	_rd.compute_list_bind_uniform_set(list, _uniform_set, 0)
	_rd.compute_list_dispatch(list, 1, 1, 1)
	_rd.compute_list_end()


## Applies one shadow arm (texture/mode/phase/fixed frame) to the shared material.
func _apply_shadow_arm(p_atlas: ImageTexture, p_mode: int, p_phase: float, p_fixed_frame: int) -> void:
	_shadow_material.set_shader_parameter("atlas", p_atlas)
	_shadow_material.set_shader_parameter("sample_mode", p_mode)
	_shadow_material.set_shader_parameter("fixed_frame", p_fixed_frame)
	_shadow_material.set_shader_parameter("timeline_phase", p_phase)
	_shadow_material.set_shader_parameter("row_index", _shadow_row)
	_shadow_material.set_shader_parameter("looping", 1 if _state_looping else 0)


## Shows/hides the VAT character root for shadow-only or combined captures.
func _set_character_visible(p_visible: bool) -> void:
	var root := _character.get("root", null) as Node3D
	if root != null:
		root.visible = p_visible


## Runs midpoint validation captures, shared-timeline checks and report output.
func _run_validation() -> void:
	await get_tree().process_frame
	DirAccess.make_dir_recursive_absolute(_shot_dir)
	var background_png := _shot_dir.path_join("background.png")
	_character["root"].visible = false
	_shadow_node.visible = false
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var background_image := _capture_png_image(background_png)
	if background_image == null:
		_fail("failed to capture background reference")
		return
	var frame_count := int(_temporal_meta["frames"])
	var report := {
		"clip": _clip_name,
		"temporal_prefix": _temporal_prefix,
		"actual_prefix": _actual_prefix,
		"driver": RenderingServer.get_current_rendering_driver_name(),
		"method": RenderingServer.get_current_rendering_method(),
		"adapter": RenderingServer.get_video_adapter_name(),
		"tile": int(_temporal_meta["tile"]),
		"frames": frame_count,
		"rows": int(_temporal_meta["rows"]),
		"orientations": int(_temporal_meta["orientations"]),
		"selected_row": _shadow_row,
		"selected_band": _sat_band,
		"selected_orientation": _sat_orientation,
		"selected_radius": _sat_radius,
		"timeline_state": {
			"clip": _state_clip,
			"duration": _state_duration,
			"looping": _state_looping,
			"playback_speed": _state_playback_speed,
			"blend_state": _state_blend_state,
			"procedural": _state_procedural,
		},
		"samples": [],
	}
	var errors: Array[String] = []
	for err in _validate_shared_timeline_helpers():
		errors.append("timeline: %s" % err)
	var min_interp_iou := 1.0
	var sum_interp_iou := 0.0
	var min_nearest_iou := 1.0
	var sum_nearest_iou := 0.0
	var max_diff_px := 0
	var max_channel_diff := 0.0
	var palette_readback_ok := true
	for sample_index in _sample_count:
		var actual_frame := int(floor((float(sample_index) + 0.5) * float(frame_count) / float(_sample_count))) % frame_count
		var actual_phase := (float(actual_frame) + 0.5) / float(frame_count)
		_state_set_phase(actual_phase)
		var mapping := _compute_timeline_sample(frame_count)
		var sample_errors: Array[String] = []
		if int(mapping["index0"]) != actual_frame:
			sample_errors.append("timeline mapping index0 %d != actual frame %d" % [int(mapping["index0"]), actual_frame])
		if absf(float(mapping["alpha"]) - 0.5) > 0.00001:
			sample_errors.append("timeline mapping midpoint alpha %.6f != 0.5" % float(mapping["alpha"]))
		var shared_phase := float(mapping["phase"])
		_dispatch_pose(_clip_index, float(mapping["time"]))
		var interp_png := _shot_dir.path_join("shadow_interp_%02d.png" % sample_index)
		var nearest_png := _shot_dir.path_join("shadow_nearest_%02d.png" % sample_index)
		var actual_png := _shot_dir.path_join("shadow_actual_%02d.png" % sample_index)
		var combined_png := _shot_dir.path_join("combined_interp_%02d.png" % sample_index)
		_character["root"].visible = false
		_shadow_node.visible = true
		_apply_shadow_arm(_temporal_texture, 0, shared_phase, 0)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var interp_image := _capture_png_image(interp_png)
		_apply_shadow_arm(_temporal_texture, 1, shared_phase, 0)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var nearest_image := _capture_png_image(nearest_png)
		_apply_shadow_arm(_actual_texture, 2, shared_phase, actual_frame)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var actual_image := _capture_png_image(actual_png)
		_character["root"].visible = true
		_shadow_node.visible = true
		_apply_shadow_arm(_temporal_texture, 0, shared_phase, 0)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var combined_image := _capture_png_image(combined_png)
		if sample_index == 0:
			palette_readback_ok = _check_palette_readback()
			if not palette_readback_ok:
				errors.append("palette readback contains non-finite values")
		var interp_vs_actual := _compare_shadow_images(interp_image, actual_image, background_image)
		var nearest_vs_actual := _compare_shadow_images(nearest_image, actual_image, background_image)
		var interp_iou := float(interp_vs_actual.get("mask_iou", 0.0))
		var nearest_iou := float(nearest_vs_actual.get("mask_iou", 0.0))
		min_interp_iou = minf(min_interp_iou, interp_iou)
		sum_interp_iou += interp_iou
		min_nearest_iou = minf(min_nearest_iou, nearest_iou)
		sum_nearest_iou += nearest_iou
		max_diff_px = maxi(max_diff_px, int(interp_vs_actual.get("mask_diff_pixels", -1)))
		max_channel_diff = maxf(max_channel_diff, float(interp_vs_actual.get("max_channel_diff", 0.0)))
		if not bool(interp_vs_actual.get("valid", false)) or not bool(nearest_vs_actual.get("valid", false)):
			sample_errors.append("shadow image comparison invalid")
		if not is_finite(interp_iou) or not is_finite(nearest_iou):
			sample_errors.append("non-finite mask IoU")
		var sample_report := {
			"sample": sample_index,
			"actual_frame": actual_frame,
			"actual_phase": actual_phase,
			"shared_state_time": float(mapping["time"]),
			"timeline_mapping": mapping,
			"interp_png": interp_png,
			"nearest_png": nearest_png,
			"actual_png": actual_png,
			"combined_png": combined_png,
			"interp_vs_actual": interp_vs_actual,
			"nearest_vs_actual": nearest_vs_actual,
		}
		(report["samples"] as Array).append(sample_report)
		for err in sample_errors:
			errors.append("sample %d: %s" % [sample_index, err])
		print("BONEVAT_M6_SAMPLE sample=%d frame=%d phase=%.5f interp_iou=%.6f nearest_iou=%.6f interp_diff_px=%d" % [
			sample_index, actual_frame, actual_phase, float(interp_vs_actual.get("mask_iou", 0.0)),
			float(nearest_vs_actual.get("mask_iou", 0.0)), int(interp_vs_actual.get("mask_diff_pixels", -1)),
		])
	var mean_interp := sum_interp_iou / float(_sample_count)
	var mean_nearest := sum_nearest_iou / float(_sample_count)
	report["palette_readback_ok"] = palette_readback_ok
	report["min_interp_mask_iou"] = min_interp_iou
	report["mean_interp_mask_iou"] = mean_interp
	report["min_nearest_mask_iou"] = min_nearest_iou
	report["mean_nearest_mask_iou"] = mean_nearest
	report["mean_linear_iou_gain_vs_nearest"] = mean_interp - mean_nearest
	report["max_interp_mask_diff_pixels"] = max_diff_px
	report["max_channel_diff"] = max_channel_diff
	report["assertions_ok"] = errors.is_empty()
	report["errors"] = errors
	var report_path := _shot_dir.path_join("bonevat_m6_report_%s_row%d.json" % [_clip_name, _shadow_row])
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file == null:
		_fail("failed to open report: %s" % report_path)
		return
	file.store_string(JSON.stringify(report, "  "))
	file.close()
	print("BONEVAT_M6_RESULT clip=%s row=%d band=%d orientation=%d samples=%d min_interp_iou=%.6f mean_interp_iou=%.6f mean_nearest_iou=%.6f mean_gain=%.6f max_diff_px=%d assertions_ok=%s report=%s" % [
		_clip_name, _shadow_row, _sat_band, _sat_orientation, _sample_count,
		min_interp_iou, mean_interp, mean_nearest, mean_interp - mean_nearest,
		max_diff_px, str(errors.is_empty()), report_path,
	])
	for err in errors:
		push_error(err)
	await _shutdown_and_quit(0 if errors.is_empty() else 1)


## Captures and saves the current viewport image, returning it for comparisons.
func _capture_png_image(p_path: String) -> Image:
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("viewport capture returned null")
		return null
	image.save_png(p_path)
	return image


## Compares two shadow-arm captures using foreground masks derived from the
## hidden-shadow/character background reference.
func _compare_shadow_images(p_a: Image, p_b: Image, p_background: Image) -> Dictionary:
	if p_a == null or p_b == null or p_background == null:
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	if p_a.get_size() != p_b.get_size() or p_a.get_size() != p_background.get_size():
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	var image_a := p_a.duplicate() as Image
	var image_b := p_b.duplicate() as Image
	var background := p_background.duplicate() as Image
	if image_a.get_format() != Image.FORMAT_RGBA8:
		image_a.convert(Image.FORMAT_RGBA8)
		image_b.convert(Image.FORMAT_RGBA8)
		background.convert(Image.FORMAT_RGBA8)
	var a := image_a.get_data()
	var b := image_b.get_data()
	var bg := background.get_data()
	if a.size() != b.size() or a.size() != bg.size():
		return {"valid": false, "mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1}
	var foreground_a := 0
	var foreground_b := 0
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
		var in_a := maxi(maxi(absi(ar - cr), absi(ag - cg)), absi(ab - cb)) > FOREGROUND_THRESHOLD
		var in_b := maxi(maxi(absi(br - cr), absi(bg_c - cg)), absi(bb - cb)) > FOREGROUND_THRESHOLD
		if in_a:
			foreground_a += 1
		if in_b:
			foreground_b += 1
		if in_a and in_b:
			intersection += 1
		if in_a or in_b:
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
		"foreground_a_pixels": foreground_a,
		"foreground_b_pixels": foreground_b,
		"mask_intersection": intersection,
		"mask_union": union,
		"mask_iou": iou,
		"mask_diff_pixels": union - intersection,
		"pixels_diff_gt16": pixels_gt16,
		"max_channel_diff": max_channel_diff,
		"mean_channel_diff_union": channel_diff_sum / float(union) if union > 0 else 0.0,
	}


## Reads back the active Bone VAT palette and checks finite values.
func _check_palette_readback() -> bool:
	var data := _rd.texture_get_data(_palette_texture, 0)
	var expected_bytes := _palette_width * 16
	if data.is_empty() or data.size() != expected_bytes:
		return false
	for f in _palette_width * 4:
		if not is_finite(data.decode_float(f * 4)):
			return false
	return true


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
	print("BONEVAT_M6_FAILED %s" % p_message)
	get_tree().quit(1)


## Detaches scene/material resources, waits for render cleanup and quits.
func _shutdown_and_quit(p_exit_code: int) -> void:
	var root := _character.get("root", null) as Node3D
	if root != null and is_instance_valid(root):
		root.queue_free()
	if _shadow_node != null and is_instance_valid(_shadow_node):
		_shadow_node.queue_free()
	if _vat_material != null:
		_vat_material.set_shader_parameter("palette_tex", null)
		_vat_material = null
	if _shadow_material != null:
		_shadow_material.set_shader_parameter("atlas", null)
		_shadow_material = null
	_temporal_texture = null
	_actual_texture = null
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
		_anim_texture, _palette_texture, _skeleton_buffer, _parents_buffer,
		_inverse_bind_buffer, _clips_buffer, _poses_buffer,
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
	_skeleton_buffer = RID()
	_parents_buffer = RID()
	_inverse_bind_buffer = RID()
	_clips_buffer = RID()
	_poses_buffer = RID()
