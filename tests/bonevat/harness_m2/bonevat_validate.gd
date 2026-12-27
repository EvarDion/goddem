## Goddem Bone VAT Milestone 2 validation harness.
##
## Loads the Milestone 1 animation/skeleton assets for human-priest, runs a
## RenderingDevice compute pass that reconstructs unique bone palettes into an
## RGBA32F texture, and renders the character with a spatial vertex shader that
## skins from that palette. A stock AnimationPlayer character is rendered with
## identical mesh subset, camera, clip, times and flat material for A/B image
## comparison and GPU palette readback checks.
##
## Run (native Vulkan, via gpu-lock):
##   godot --path W:\Work\Godot\animation-bench-webgpu res://bonevat/bonevat_validate.tscn \
##     --resolution 960x540 -- --clip=Walk --samples=6 \
##     --shot_dir=W:\temp\bonevat_m2
##
## Options (after `--`):
##   --clip=Walk          Animation clip name in the animation asset
##   --samples=N          Number of validation sample times (default 6)
##   --shot_dir=PATH      Directory for A/B PNG captures and report JSON
##   --asset_dir=DIR      res:// directory containing the baked Bone VAT assets
##   --model=PATH         res:// path to the source GLB character
##   --no_readback=1      Skip GPU palette texture readback checks
extends Node3D

const DEFAULT_CLIP := "Walk"
const DEFAULT_SAMPLES := 6
const ASSET_DIR := "res://bonevat"
const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const SHOT_DIR := "W:/temp/bonevat_m2"
const COMPUTE_SHADER_PATH := "res://bonevat/bonevat_palette_compute.glsl"
const VERTEX_SHADER_PATH := "res://bonevat/bonevat_vertex_skin.gdshader"
const CHARACTER_ALBEDO := Color(0.76, 0.78, 0.82, 1.0)
const BACKGROUND_COLOR := Color(0.035, 0.05, 0.08, 1.0)

var _clip_name := DEFAULT_CLIP
var _sample_count := DEFAULT_SAMPLES
var _shot_dir := SHOT_DIR
var _asset_dir := ASSET_DIR
var _model_path := MODEL_PATH
var _do_readback := true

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
var _stock_material: StandardMaterial3D
var _stock: Dictionary = {}
var _vat: Dictionary = {}

var _skeleton_meta: Dictionary = {}
var _animation_meta: Dictionary = {}
var _anim_image_data: PackedByteArray
var _bone_count := 0
var _clip_index := 0
var _clip_meta: Dictionary = {}
var _palette_width := 0
var _palette_height := 1
var _failed := false


## Entry point: parse options, build scene/characters/RD resources and start validation.
func _ready() -> void:
	_parse_options()
	_setup_environment()
	if not _load_assets():
		_fail("failed to load Bone VAT assets")
		return
	if not _setup_rendering_device():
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
			"clip":
				_clip_name = value
			"samples":
				_sample_count = maxi(2, int(value))
			"shot_dir":
				_shot_dir = value
			"asset_dir":
				_asset_dir = value
			"model":
				_model_path = value
			"no_readback":
				_do_readback = value != "1"


## Builds the minimal comparison scene: background, camera and flat unshaded materials.
func _setup_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = BACKGROUND_COLOR
	world_env.environment = env
	add_child(world_env)

	var camera := Camera3D.new()
	camera.fov = 35.0
	add_child(camera)
	camera.look_at_from_position(Vector3(0.0, 1.05, 4.2), Vector3(0.0, 0.95, 0.0), Vector3.UP)
	camera.current = true

	_stock_material = StandardMaterial3D.new()
	_stock_material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	_stock_material.albedo_color = CHARACTER_ALBEDO
	_stock_material.cull_mode = BaseMaterial3D.CULL_BACK
	_stock_material.metallic = 0.0
	_stock_material.roughness = 1.0


## Loads and validates the animation metadata, skeleton metadata and DDS bytes.
func _load_assets() -> bool:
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
	var expected_signature := str(_animation_meta.get("skeleton_signature", ""))
	var skeleton_signature := str(_skeleton_meta.get("compatibility_signature", ""))
	if expected_signature != skeleton_signature:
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
	var dds_bytes := FileAccess.get_file_as_bytes(dds_path)
	var image := Image.new()
	var err := image.load_dds_from_buffer(dds_bytes)
	if err != OK:
		push_error("failed to load Bone VAT DDS: %s" % error_string(err))
		return false
	if image.get_format() != Image.FORMAT_RGBAH:
		push_error("Bone VAT DDS is not RGBA16F (format=%d)" % image.get_format())
		return false
	var width := int(_animation_meta.get("width", 0))
	var height := int(_animation_meta.get("height", 0))
	if image.get_width() != width or image.get_height() != height:
		push_error("Bone VAT DDS size mismatch: image=%s meta=%dx%d" % [str(image.get_size()), width, height])
		return false
	if image.get_data().size() != width * height * 8:
		push_error("Bone VAT RGBA16F payload size mismatch")
		return false
	_anim_image_data = image.get_data()
	return true


## Creates RD shader/pipeline, textures, skeleton/clip/pose buffers and uniform set.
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
	_compute_shader = _rd.shader_create_from_spirv(spirv, "bonevat_palette")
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
	_palette_height = 1
	var format := RDTextureFormat.new()
	format.width = _palette_width
	format.height = _palette_height
	format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
	format.usage_bits = (
		RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
		| RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
		| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	)
	if not _rd.texture_is_format_supported_for_usage(format.format, format.usage_bits):
		_fail("RGBA32F storage+samping palette texture unsupported on this device")
		return false
	_palette_texture = _rd.texture_create(format, RDTextureView.new())
	if not _palette_texture.is_valid():
		_fail("failed to create Bone VAT palette texture")
		return false
	_palette_view = Texture2DRD.new()
	_palette_view.texture_rd_rid = _palette_texture
	return true


## Appends a storage-buffer uniform binding to the compute uniform list.
func _append_buffer_uniform(p_uniforms: Array[RDUniform], p_binding: int, p_buffer: RID) -> void:
	var uniform := RDUniform.new()
	uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	uniform.binding = p_binding
	uniform.add_id(p_buffer)
	p_uniforms.append(uniform)


## Returns true when all supplied RIDs are valid.
func _validate_buffers(p_buffers: Array[RID]) -> bool:
	for rid in p_buffers:
		if not rid.is_valid():
			_fail("failed to create Bone VAT RD buffer")
			return false
	return true


## Instantiates stock AnimationPlayer and Bone VAT characters from the same GLB.
func _setup_characters() -> bool:
	_stock = _instantiate_character(false)
	if _stock.is_empty():
		_fail("failed to set up stock comparison character")
		return false
	_vat = _instantiate_character(true)
	if _vat.is_empty():
		_fail("failed to set up Bone VAT character")
		return false
	(_stock["root"] as Node3D).visible = false
	(_vat["root"] as Node3D).visible = false
	return true


## Instantiates one character scene, hides non-skinned props and configures stock or VAT mode.
func _instantiate_character(p_bonevat: bool) -> Dictionary:
	var scene := load(_model_path) as PackedScene
	if scene == null:
		push_error("failed to load model scene: %s" % _model_path)
		return {}
	var root := scene.instantiate() as Node3D
	if root == null:
		push_error("model scene root is not Node3D")
		return {}
	add_child(root)
	var result := {
		"root": root,
		"skeleton": null,
		"player": null,
		"skin": null,
		"meshes": [],
	}
	_collect_character_nodes(root, result)
	if result["player"] != null:
		var player := result["player"] as AnimationPlayer
		if player.has_animation(_clip_name):
			player.play(_clip_name)
			player.pause()
		else:
			push_warning("stock AnimationPlayer missing clip '%s'" % _clip_name)
	for mesh_variant in (result["meshes"] as Array):
		var mesh_instance := mesh_variant as MeshInstance3D
		mesh_instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		if p_bonevat:
			mesh_instance.skin = null
			mesh_instance.skeleton = NodePath("")
			mesh_instance.material_override = _vat_material
			mesh_instance.set_instance_shader_parameter("pose_id", 0)
		else:
			mesh_instance.material_override = _stock_material
			if result["skin"] == null:
				result["skin"] = mesh_instance.skin
	return result


## Recursively collects the first skeleton/player and all skinned meshes; hides props.
func _collect_character_nodes(p_node: Node, r_result: Dictionary) -> void:
	if p_node is Skeleton3D and r_result["skeleton"] == null:
		r_result["skeleton"] = p_node
	elif p_node is AnimationPlayer and r_result["player"] == null:
		r_result["player"] = p_node
	elif p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null and mesh_instance.skin != null:
			(r_result["meshes"] as Array).append(mesh_instance)
		else:
			# Non-skinned BoneAttachment props are out of scope for the M2
			# skinned-mesh equivalence validation; hide them in both arms.
			mesh_instance.visible = false
	for child in p_node.get_children():
		_collect_character_nodes(child, r_result)


## Updates the pose buffer for the single active pose and dispatches one compute workgroup.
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


## Runs the A/B sample loop, palette readback checks, captures PNGs and writes the report.
func _run_validation() -> void:
	await get_tree().process_frame
	DirAccess.make_dir_recursive_absolute(_shot_dir)
	var stock_root := _stock["root"] as Node3D
	var vat_root := _vat["root"] as Node3D
	var stock_player := _stock["player"] as AnimationPlayer
	var duration := float(_clip_meta.get("duration", 1.0))
	var source_duration := float(_clip_meta.get("source_duration", duration))
	var usable_duration := minf(duration, source_duration)
	var times: Array[float] = []
	times.append(0.0)
	for i in range(1, _sample_count - 1):
		var fraction := (float(i) + 0.37) / float(_sample_count)
		times.append(clampf(fraction * usable_duration, 0.0, usable_duration - 0.0001))
	if _sample_count > 1:
		times.append(usable_duration - 0.0005)

	var report := {
		"clip": _clip_name,
		"sample_rate": float(_animation_meta.get("sample_rate", 30.0)),
		"bone_count": _bone_count,
		"driver": RenderingServer.get_current_rendering_driver_name(),
		"method": RenderingServer.get_current_rendering_method(),
		"adapter": RenderingServer.get_video_adapter_name(),
		"times": times,
		"samples": [],
	}
	var max_palette_pos_error := 0.0
	var max_palette_basis_error := 0.0
	var max_palette_row_error := 0.0
	var min_mask_iou := 1.0
	var max_mask_diff_pixels := 0
	var max_pixels_diff_gt16 := 0
	var max_image_channel_diff := 0.0
	for sample_index in times.size():
		var time := times[sample_index]
		stock_root.visible = true
		vat_root.visible = false
		if stock_player != null:
			stock_player.seek(time, true)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var stock_png := _shot_dir.path_join("stock_%s_%02d.png" % [_clip_name, sample_index])
		var stock_image := _capture_png(stock_png)

		stock_root.visible = false
		vat_root.visible = true
		_dispatch_pose(_clip_index, time)
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var vat_png := _shot_dir.path_join("vat_%s_%02d.png" % [_clip_name, sample_index])
		var vat_image := _capture_png(vat_png)
		var sample_report := {
			"index": sample_index,
			"time": time,
			"stock_png": stock_png,
			"vat_png": vat_png,
		}
		var image_result := _compare_capture_images(stock_image, vat_image)
		sample_report.merge(image_result, true)
		min_mask_iou = minf(min_mask_iou, float(image_result.get("mask_iou", 1.0)))
		max_mask_diff_pixels = maxi(max_mask_diff_pixels, int(image_result.get("mask_diff_pixels", 0)))
		max_pixels_diff_gt16 = maxi(max_pixels_diff_gt16, int(image_result.get("pixels_diff_gt16", 0)))
		max_image_channel_diff = maxf(max_image_channel_diff, float(image_result.get("max_channel_diff", 0.0)))
		if _do_readback:
			await get_tree().process_frame
			var palette_result := _compare_palette_to_stock()
			sample_report.merge(palette_result, true)
			max_palette_pos_error = maxf(max_palette_pos_error, float(palette_result.get("max_position_error", 0.0)))
			max_palette_basis_error = maxf(max_palette_basis_error, float(palette_result.get("max_basis_error", 0.0)))
			max_palette_row_error = maxf(max_palette_row_error, float(palette_result.get("max_row_error", 0.0)))
		(report["samples"] as Array).append(sample_report)
		print("BONEVAT_M2_SAMPLE index=%d time=%.5f max_pos_err=%.6f max_basis_err=%.6f max_row_err=%.6f mask_iou=%.6f mask_diff_px=%d pixels_gt16=%d max_channel_diff=%.1f" % [
			sample_index,
			time,
			float(sample_report.get("max_position_error", -1.0)),
			float(sample_report.get("max_basis_error", -1.0)),
			float(sample_report.get("max_row_error", -1.0)),
			float(image_result.get("mask_iou", 1.0)),
			int(image_result.get("mask_diff_pixels", 0)),
			int(image_result.get("pixels_diff_gt16", 0)),
			float(image_result.get("max_channel_diff", 0.0)),
		])

	# Side-by-side visual capture at mid-clip.
	stock_root.visible = true
	vat_root.visible = true
	stock_root.position = Vector3(-0.85, 0.0, 0.0)
	vat_root.position = Vector3(0.85, 0.0, 0.0)
	var side_time := usable_duration * 0.47
	if stock_player != null:
		stock_player.seek(side_time, true)
	_dispatch_pose(_clip_index, side_time)
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var side_png := _shot_dir.path_join("side_by_side_%s.png" % _clip_name)
	_capture_png(side_png)
	report["side_by_side_png"] = side_png
	report["max_palette_position_error"] = max_palette_pos_error
	report["max_palette_basis_error"] = max_palette_basis_error
	report["max_palette_row_error"] = max_palette_row_error
	report["min_mask_iou"] = min_mask_iou
	report["max_mask_diff_pixels"] = max_mask_diff_pixels
	report["max_pixels_diff_gt16"] = max_pixels_diff_gt16
	report["max_image_channel_diff"] = max_image_channel_diff
	var report_path := _shot_dir.path_join("bonevat_m2_report_%s.json" % _clip_name)
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file != null:
		file.store_string(JSON.stringify(report, "  "))
		file.close()
	print("BONEVAT_M2_RESULT clip=%s samples=%d max_palette_pos_err=%.6f max_palette_basis_err=%.6f max_palette_row_err=%.6f min_mask_iou=%.6f max_mask_diff_px=%d max_pixels_gt16=%d report=%s" % [
		_clip_name, times.size(), max_palette_pos_error, max_palette_basis_error, max_palette_row_error,
		min_mask_iou, max_mask_diff_pixels, max_pixels_diff_gt16, report_path,
	])
	await _shutdown_and_quit(0)


## Captures the current viewport image, saves it as PNG and returns it.
func _capture_png(p_path: String) -> Image:
	var image := get_viewport().get_texture().get_image()
	if image == null:
		push_error("viewport capture returned null")
		return null
	image.save_png(p_path)
	return image


## Compares two RGBA8 captures: silhouette mask IoU and channel differences.
## The background is sampled from the top-left pixel of the stock capture;
## character pixels differ from it by more than 6/255 on any channel.
func _compare_capture_images(p_stock: Image, p_vat: Image) -> Dictionary:
	if p_stock == null or p_vat == null:
		return {"mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1, "max_channel_diff": -1.0}
	if p_stock.get_size() != p_vat.get_size() or p_stock.get_format() != p_vat.get_format():
		return {"mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1, "max_channel_diff": -1.0}
	var stock_image := p_stock.duplicate() as Image
	var vat_image := p_vat.duplicate() as Image
	if stock_image.get_format() != Image.FORMAT_RGBA8:
		stock_image.convert(Image.FORMAT_RGBA8)
		vat_image.convert(Image.FORMAT_RGBA8)
	var a := stock_image.get_data()
	var b := vat_image.get_data()
	if a.size() != b.size():
		return {"mask_iou": 0.0, "mask_diff_pixels": -1, "pixels_diff_gt16": -1, "max_channel_diff": -1.0}
	var bg_r := int(a[0])
	var bg_g := int(a[1])
	var bg_b := int(a[2])
	var stock_pixels := 0
	var vat_pixels := 0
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
		var bg := int(b[i + 1])
		var bb := int(b[i + 2])
		var in_stock := maxi(maxi(absi(ar - bg_r), absi(ag - bg_g)), absi(ab - bg_b)) > 6
		var in_vat := maxi(maxi(absi(br - bg_r), absi(bg - bg_g)), absi(bb - bg_b)) > 6
		if in_stock:
			stock_pixels += 1
		if in_vat:
			vat_pixels += 1
		if in_stock and in_vat:
			intersection += 1
		if in_stock or in_vat:
			union += 1
			channel_diff_sum += float(absi(ar - br) + absi(ag - bg) + absi(ab - bb)) / 3.0
		var dr := absi(ar - br)
		var dg := absi(ag - bg)
		var db := absi(ab - bb)
		var dmax := maxi(maxi(dr, dg), db)
		if dmax > 16:
			pixels_gt16 += 1
		max_channel_diff = maxf(max_channel_diff, float(dmax))
		i += 4
	var iou := float(intersection) / float(union) if union > 0 else 1.0
	return {
		"stock_pixels": stock_pixels,
		"vat_pixels": vat_pixels,
		"mask_intersection": intersection,
		"mask_union": union,
		"mask_iou": iou,
		"mask_diff_pixels": union - intersection,
		"pixels_diff_gt16": pixels_gt16,
		"max_channel_diff": max_channel_diff,
		"mean_channel_diff_union": channel_diff_sum / float(union) if union > 0 else 0.0,
	}


## Reads the GPU palette back and compares each bone's skin matrix with the
## stock Skeleton3D pose * Skin bind pose.
func _compare_palette_to_stock() -> Dictionary:
	var data := _rd.texture_get_data(_palette_texture, 0)
	if data.is_empty():
		return {
			"readback_ok": false,
			"max_position_error": -1.0,
			"max_basis_error": -1.0,
			"max_row_error": -1.0,
		}
	var bytes_expected := _palette_width * _palette_height * 16
	if data.size() != bytes_expected:
		return {
			"readback_ok": false,
			"readback_bytes": data.size(),
			"readback_expected_bytes": bytes_expected,
			"max_position_error": -1.0,
			"max_basis_error": -1.0,
			"max_row_error": -1.0,
		}
	var stock_skeleton := _stock["skeleton"] as Skeleton3D
	var stock_skin := _stock["skin"] as Skin
	if stock_skeleton == null or stock_skin == null:
		return {
			"readback_ok": false,
			"max_position_error": -1.0,
			"max_basis_error": -1.0,
			"max_row_error": -1.0,
		}
	var bind_by_name := {}
	for bind_index in stock_skin.get_bind_count():
		var bind_name := stock_skin.get_bind_name(bind_index)
		if String(bind_name) != "":
			bind_by_name[String(bind_name)] = bind_index
	var bones: Array = _skeleton_meta.get("bones", [])
	var max_pos_error := 0.0
	var max_basis_error := 0.0
	var max_row_error := 0.0
	var max_pos_bone := ""
	for b in _bone_count:
		var bone_name := str((bones[b] as Dictionary).get("name", ""))
		var stock_bone := stock_skeleton.find_bone(bone_name)
		if stock_bone < 0 or not bind_by_name.has(bone_name):
			continue
		var bind_pose: Transform3D = stock_skin.get_bind_pose(int(bind_by_name[bone_name]))
		var expected: Transform3D = stock_skeleton.get_bone_global_pose(stock_bone) * bind_pose
		var base_offset := b * 3 * 16
		var r0 := Vector4(
			data.decode_float(base_offset + 0),
			data.decode_float(base_offset + 4),
			data.decode_float(base_offset + 8),
			data.decode_float(base_offset + 12))
		var r1 := Vector4(
			data.decode_float(base_offset + 16),
			data.decode_float(base_offset + 20),
			data.decode_float(base_offset + 24),
			data.decode_float(base_offset + 28))
		var r2 := Vector4(
			data.decode_float(base_offset + 32),
			data.decode_float(base_offset + 36),
			data.decode_float(base_offset + 40),
			data.decode_float(base_offset + 44))
		var basis := Basis(
			Vector3(r0.x, r1.x, r2.x),
			Vector3(r0.y, r1.y, r2.y),
			Vector3(r0.z, r1.z, r2.z))
		var got := Transform3D(basis, Vector3(r0.w, r1.w, r2.w))
		var expected_columns := [
			expected.basis.x, expected.basis.y, expected.basis.z,
		]
		var got_columns := [
			got.basis.x, got.basis.y, got.basis.z,
		]
		var basis_error := 0.0
		for col in 3:
			basis_error = maxf(basis_error, (expected_columns[col] as Vector3).distance_to(got_columns[col] as Vector3))
		var pos_error := expected.origin.distance_to(got.origin)
		if pos_error > max_pos_error:
			max_pos_error = pos_error
			max_pos_bone = bone_name
		max_basis_error = maxf(max_basis_error, basis_error)
		var row_error := maxf(
			maxf(absf(r0.x - expected.basis.x.x), absf(r0.y - expected.basis.y.x)),
			maxf(absf(r0.z - expected.basis.z.x), absf(r0.w - expected.origin.x)))
		row_error = maxf(row_error, maxf(absf(r1.x - expected.basis.x.y), absf(r1.y - expected.basis.y.y)))
		row_error = maxf(row_error, maxf(absf(r1.z - expected.basis.z.y), absf(r1.w - expected.origin.y)))
		row_error = maxf(row_error, maxf(absf(r2.x - expected.basis.x.z), absf(r2.y - expected.basis.y.z)))
		row_error = maxf(row_error, maxf(absf(r2.z - expected.basis.z.z), absf(r2.w - expected.origin.z)))
		max_row_error = maxf(max_row_error, row_error)
	return {
		"readback_ok": true,
		"max_position_error": max_pos_error,
		"max_basis_error": max_basis_error,
		"max_row_error": max_row_error,
		"max_position_bone": max_pos_bone,
	}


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
	print("BONEVAT_M2_FAILED %s" % p_message)
	get_tree().quit(1)


## Detaches character materials and RD resources, waits for render-thread
## cleanup, then quits with p_exit_code (avoids use-after-free during shutdown).
func _shutdown_and_quit(p_exit_code: int) -> void:
	for arm in [_stock, _vat]:
		var root := (arm as Dictionary).get("root", null) as Node3D
		if root != null and is_instance_valid(root):
			root.queue_free()
	if _vat_material != null:
		_vat_material.set_shader_parameter("palette_tex", null)
		_vat_material = null
	if _palette_view != null:
		_palette_view.texture_rd_rid = RID()
		_palette_view = null
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	_cleanup()
	get_tree().quit(p_exit_code)


## Frees RD resources created by this harness and clears their RID slots.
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
