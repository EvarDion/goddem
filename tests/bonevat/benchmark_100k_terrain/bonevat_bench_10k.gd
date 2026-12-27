## Goddem Bone VAT 10K benchmark mode (experimental prototype).
##
## Extends the existing Avatar Animation Benchmark (main.gd) so the same
## 10,000-avatar grid, camera, SAT shadow atlas pipeline, RuntimeProfiler,
## memory/VRAM counters and reporting are reused, but every avatar is rendered
## from shared Bone VAT palettes via MultiMesh instead of per-avatar
## Skeleton3D + AnimationPlayer nodes.
##
## The active clip is sampled by the M2 shared-palette compute shader into one
## palette row per (skeleton reference pose, quantized phase bucket). The
## number of buckets is configurable with `--vat_buckets=N` (default 64). Each
## MultiMesh instance carries its initial normalized phase offset in custom
## data; the vertex shader computes phase = fract(shared_timeline_phase +
## instance_offset), selects pose_id = skeleton_row_base + nearest_bucket, and
## skins 4 influences directly from the palette texture. The SAT shadow shader
## receives the same shared timeline phase so skeletal animation and SAT
## shadows stay synchronized.
##
## Typical run (native Vulkan, gpu-lock exclusive):
##   godot --path W:\Work\Godot\animation-bench-webgpu \
##     res://bonevat/bonevat_bench_10k.tscn --rendering-method forward_plus \
##     --rendering-driver vulkan --resolution 1280x720 --disable-vsync -- \
##     --count=10000 --clip=Walk --anim=1 --models=4 --shadows=1 --sat=1 \
##     --sat_rep=sdf --sat_dir=res://sat/single96 --sat_shadow_map=0,0,0,0 \
##     --gdr=enabled --gdr_anim_lod_buckets=4 --profile=1 --profile_nodes=64 \
##     --sample_seconds=5 --hud=0 --quit=1 --arm=vat
##
## Notes / prototype limitations:
## - Non-skinned attachment props are hidden; materials are flat unshaded
##   per-model tints; hatched static camera/sun benchmark path only (moving-root
##   avatar transforms and clip-switch animations are not implemented here).
## - Palette rows are rebuilt every frame with one batched compute dispatch
##   (pose_capacity workgroups); phase bucketing quantizes each avatar's pose
##   to the nearest bucket centre using the shared M5 rule.
extends "res://main.gd"

const VAT_COMPUTE_SHADER_PATH := "res://bonevat/bonevat_crowd_compute.glsl"
const VAT_SKIN_SHADER_PATH := "res://bonevat/bonevat_multimesh_skin.gdshader"
const VAT_FLAT_SHADER_PATH := "res://bonevat/bonevat_flat_parity.gdshader"
const VAT_ASSET_DIR := "res://bonevat"
const VAT_DEFAULT_BUCKETS := 64
const VAT_MAX_BUCKETS := 512
const VAT_SKELETON_FILES := {
	"elf-hunter": "elf-hunter.skeleton.json",
	"dwarf-knight": "dwarf-knight.skeleton.json",
	"dwarf-berserker": "dwarf-berserker.skeleton.json",
	"human-priest": "human-priest_all.skeleton.json",
}
const VAT_MODEL_TINTS := [
	Color(0.72, 0.78, 0.86),
	Color(0.86, 0.66, 0.56),
	Color(0.56, 0.76, 0.58),
	Color(0.82, 0.76, 0.56),
]

var _vat_animation_meta: Dictionary = {}
var _vat_clip_meta: Dictionary = {}
var _vat_anim_image_data := PackedByteArray()
var _vat_buckets := VAT_DEFAULT_BUCKETS
var _vat_plain_mm := false
var _vat_phase := 0.0
var _vat_duration := 1.0
var _vat_clip_index := 0
var _vat_last_usec := 0
var _vat_dispatch_usec := 0
var _vat_dispatch_count := 0
var _vat_model_count := 0
var _vat_max_bones := 0
var _vat_palette_width := 0
var _vat_pose_capacity := 0
var _vat_multimesh_count := 0
var _vat_mesh_part_count := 0
var _vat_ready := false

var _vat_rd: RenderingDevice
var _vat_compute_shader: RID
var _vat_compute_pipeline: RID
var _vat_uniform_set: RID
var _vat_sampler: RID
var _vat_anim_texture: RID
var _vat_palette_texture: RID
var _vat_palette_view: Texture2DRD
var _vat_skeleton_info_buffer: RID
var _vat_skeleton_ref_buffer: RID
var _vat_parents_buffer: RID
var _vat_inverse_bind_buffer: RID
var _vat_clips_buffer: RID
var _vat_poses_buffer: RID
var _vat_skeleton_setups: Array[Dictionary] = []
var _vat_materials: Array[ShaderMaterial] = []
var _vat_alpha_materials: Array[ShaderMaterial] = []
var _vat_multimeshes: Array[MultiMeshInstance3D] = []


## Parses base benchmark options plus VAT-specific `--vat_buckets=N`.
func _parse_options() -> void:
	super._parse_options()
	var params: Dictionary = _collect_options()
	if params.has("vat_buckets"):
		_vat_buckets = clampi(int(str(params["vat_buckets"])), 1, VAT_MAX_BUCKETS)
	if params.has("vat_plain_mm"):
		_vat_plain_mm = str(params["vat_plain_mm"]) == "1"


## Replaces per-avatar scene instances with shared VAT MultiMeshes while keeping
## lightweight placeholder roots for the shared SAT shadow layout.
func _spawn_avatars(p_scenes: Array[PackedScene], p_model_slots: int) -> void:
	_vat_model_count = mini(p_model_slots, p_scenes.size())
	var setup_ok := _setup_vat_plain_materials() if _vat_plain_mm else _setup_vat_assets(p_scenes)
	if _vat_model_count < 1 or not setup_ok:
		push_error("VAT benchmark setup failed")
		get_tree().quit(1)
		return
	var grid_half_x := (float(_grid_cols) - 1.0) * 0.5 * GRID_SPACING
	var grid_half_z := (float(_grid_rows) - 1.0) * 0.5 * GRID_SPACING
	for i in _count:
		var col := i % _grid_cols
		var row := i / _grid_cols
		var avatar_x := (float(col) - float(_grid_cols - 1) * 0.5) * GRID_SPACING
		var avatar_z := (float(row) - float(_grid_rows - 1) * 0.5) * GRID_SPACING
		var base_yaw := deg_to_rad(_avatar_yaw_deg + float(i) * _avatar_yaw_step_deg)
		var root := Node3D.new()
		root.name = "VatAvatar_%d" % i
		var avatar_y := _terrain_height_at(avatar_x, avatar_z) if _terrain_enabled else 0.0
		root.position = Vector3(avatar_x, avatar_y, avatar_z)
		root.rotation.y = base_yaw
		add_child(root)
		_avatars.append(root)
		_avatar_base_positions.append(root.position)
		_avatar_base_yaws.append(base_yaw)
		_instances += 1
	_create_vat_multimeshes(p_scenes, grid_half_x, grid_half_z)
	if _vat_plain_mm:
		_vat_duration = maxf(float(_vat_clip_meta.get("duration", 1.0)), 0.001)
		_vat_ready = true
		return
	for mat in _vat_materials:
		mat.set_shader_parameter("timeline_phase", _vat_shader_timeline_phase())
	_vat_dispatch_palette()
	_vat_ready = true


## Creates flat unshaded per-model materials for the plain MultiMesh rendering
## floor control (no VAT assets, Compute pipeline or palette skinning).
func _setup_vat_plain_materials() -> bool:
	var flat_shader := load(VAT_FLAT_SHADER_PATH) as Shader
	if flat_shader == null:
		push_error("missing flat parity shader: %s" % VAT_FLAT_SHADER_PATH)
		return false
	_vat_materials.clear()
	for slot in _vat_model_count:
		var material := ShaderMaterial.new()
		material.shader = flat_shader
		material.set_shader_parameter("albedo", VAT_MODEL_TINTS[slot % VAT_MODEL_TINTS.size()])
		_vat_materials.append(material)
	return true


## Loads VAT animation/skeleton assets, RD compute resources and model materials.
func _setup_vat_assets(p_scenes: Array[PackedScene]) -> bool:
	if not _load_vat_animation_assets():
		return false
	if not _load_vat_skeleton_setups():
		return false
	if not _setup_vat_rendering_device():
		return false
	return _build_vat_unified_buffers()


## Loads the shared Bone VAT animation metadata and RGBA16F DDS payload.
func _load_vat_animation_assets() -> bool:
	var meta_path := VAT_ASSET_DIR.path_join("human-priest_all.bvat.json")
	if not FileAccess.file_exists(meta_path):
		push_error("missing VAT animation metadata: %s" % meta_path)
		return false
	var parsed = JSON.parse_string(FileAccess.get_file_as_string(meta_path))
	if not (parsed is Dictionary):
		push_error("invalid VAT animation metadata")
		return false
	_vat_animation_meta = parsed
	var clips: Array = _vat_animation_meta.get("clips", [])
	_vat_clip_index = -1
	for i in clips.size():
		var clip_def: Dictionary = clips[i]
		if str(clip_def.get("name", "")) == _clip:
			_vat_clip_index = i
			break
	if _vat_clip_index < 0:
		push_error("VAT clip '%s' not found in animation asset" % _clip)
		return false
	_vat_clip_meta = clips[_vat_clip_index]
	_vat_duration = maxf(float(_vat_clip_meta.get("duration", 1.0)), 0.001)
	var dds_path := VAT_ASSET_DIR.path_join(str(_vat_animation_meta.get("texture", "")))
	if not FileAccess.file_exists(dds_path):
		push_error("missing VAT animation DDS: %s" % dds_path)
		return false
	var image := Image.new()
	var err := image.load_dds_from_buffer(FileAccess.get_file_as_bytes(dds_path))
	if err != OK or image.get_format() != Image.FORMAT_RGBAH:
		push_error("failed to load VAT RGBA16F DDS: %s" % error_string(err))
		return false
	_vat_anim_image_data = image.get_data()
	return true


## Loads one compatible skeleton JSON per benchmark model slot.
func _load_vat_skeleton_setups() -> bool:
	_vat_skeleton_setups.clear()
	_vat_max_bones = 0
	var expected_signature := str(_vat_animation_meta.get("skeleton_signature", ""))
	for slot in _vat_model_count:
		var model_path := String(MODEL_PATHS[slot])
		var stem := model_path.get_file().get_basename()
		var file_name := str(VAT_SKELETON_FILES.get(stem, stem + ".skeleton.json"))
		var path := VAT_ASSET_DIR.path_join(file_name)
		if not FileAccess.file_exists(path):
			push_error("missing VAT skeleton asset: %s" % path)
			return false
		var parsed = JSON.parse_string(FileAccess.get_file_as_string(path))
		if not (parsed is Dictionary):
			push_error("invalid VAT skeleton JSON: %s" % path)
			return false
		var meta: Dictionary = parsed
		if str(meta.get("compatibility_signature", "")) != expected_signature:
			push_error("VAT skeleton signature mismatch: %s" % path)
			return false
		var bones: Array = meta.get("bones", [])
		var count := bones.size()
		if count <= 0 or count > 64:
			push_error("unsupported VAT skeleton bone count %d in %s" % [count, path])
			return false
		_vat_max_bones = maxi(_vat_max_bones, count)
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
				push_error("VAT skeleton bone %d missing inverse_bind" % b)
				return false
			for k in 16:
				inverse_bind[b * 16 + k] = float(ib[k])
		_vat_skeleton_setups.append({
			"id": stem,
			"signature": expected_signature,
			"bone_count": count,
			"rest_pos": rest_pos,
			"rest_rot": rest_rot,
			"rest_scale": rest_scale,
			"parents": parents,
			"inverse_bind": inverse_bind,
		})
	return true


## Creates the compute pipeline, palette texture, uniform set and model materials.
func _setup_vat_rendering_device() -> bool:
	_vat_rd = RenderingServer.get_rendering_device()
	if _vat_rd == null:
		push_error("no RenderingDevice for VAT benchmark")
		return false
	var source := RDShaderSource.new()
	source.source_compute = _read_vat_text_without_bom(VAT_COMPUTE_SHADER_PATH)
	var spirv := _vat_rd.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		push_error("VAT compute shader compile error: %s" % (spirv.compile_error_compute if spirv != null else "null"))
		return false
	_vat_compute_shader = _vat_rd.shader_create_from_spirv(spirv, "bonevat_bench_crowd_palette")
	if not _vat_compute_shader.is_valid():
		push_error("failed to create VAT compute shader")
		return false
	_vat_compute_pipeline = _vat_rd.compute_pipeline_create(_vat_compute_shader)
	if not _vat_compute_pipeline.is_valid():
		push_error("failed to create VAT compute pipeline")
		return false
	var sampler_state := RDSamplerState.new()
	sampler_state.mag_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.min_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.mip_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	sampler_state.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	sampler_state.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	_vat_sampler = _vat_rd.sampler_create(sampler_state)
	var anim_format := RDTextureFormat.new()
	anim_format.width = int(_vat_animation_meta.get("width", 0))
	anim_format.height = int(_vat_animation_meta.get("height", 0))
	anim_format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	anim_format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	_vat_anim_texture = _vat_rd.texture_create(anim_format, RDTextureView.new(), [_vat_anim_image_data])
	if not _vat_anim_texture.is_valid():
		push_error("failed to create VAT animation RD texture")
		return false
	_vat_palette_width = _vat_max_bones * 3
	_vat_pose_capacity = _vat_model_count * _vat_buckets
	var palette_format := RDTextureFormat.new()
	palette_format.width = _vat_palette_width
	palette_format.height = _vat_pose_capacity
	palette_format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
	palette_format.usage_bits = (
		RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
		| RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
		| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	)
	if not _vat_rd.texture_is_format_supported_for_usage(palette_format.format, palette_format.usage_bits):
		push_error("RGBA32F storage+sampling palette unsupported")
		return false
	_vat_palette_texture = _vat_rd.texture_create(palette_format, RDTextureView.new())
	if not _vat_palette_texture.is_valid():
		push_error("failed to create VAT palette texture")
		return false
	_vat_palette_view = Texture2DRD.new()
	_vat_palette_view.texture_rd_rid = _vat_palette_texture
	var skin_shader := load(VAT_SKIN_SHADER_PATH) as Shader
	if skin_shader == null:
		push_error("failed to load VAT MultiMesh skin shader")
		return false
	_vat_materials.clear()
	for slot in _vat_model_count:
		var material := ShaderMaterial.new()
		material.shader = skin_shader
		material.set_shader_parameter("palette_tex", _vat_palette_view)
		material.set_shader_parameter("phase_buckets", _vat_buckets)
		material.set_shader_parameter("skeleton_row_base", slot * _vat_buckets)
		material.set_shader_parameter("timeline_phase", 0.0)
		material.set_shader_parameter("albedo", VAT_MODEL_TINTS[slot % VAT_MODEL_TINTS.size()])
		_vat_materials.append(material)
	return true


## Packs unified skeleton/clip/pose storage buffers and creates the compute set.
func _build_vat_unified_buffers() -> bool:
	var info_bytes := PackedByteArray()
	info_bytes.resize(_vat_skeleton_setups.size() * 16)
	var ref_floats := PackedFloat32Array()
	var all_parents := PackedInt32Array()
	var all_bind := PackedFloat32Array()
	var bone_offset := 0
	for setup_index in _vat_skeleton_setups.size():
		var setup := _vat_skeleton_setups[setup_index]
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
	var clips: Array = _vat_animation_meta.get("clips", [])
	clips_bytes.resize(clips.size() * 16)
	for i in clips.size():
		var clip_def: Dictionary = clips[i]
		clips_bytes.encode_u32(i * 16 + 0, int(clip_def.get("row_offset", 0)))
		clips_bytes.encode_u32(i * 16 + 4, int(clip_def.get("frame_count", 0)))
		clips_bytes.encode_u32(i * 16 + 8, 1 if bool(clip_def.get("looping", true)) else 0)
		clips_bytes.encode_u32(i * 16 + 12, 0)
	_vat_skeleton_info_buffer = _vat_rd.storage_buffer_create(info_bytes.size(), info_bytes)
	_vat_skeleton_ref_buffer = _vat_rd.storage_buffer_create(ref_floats.size() * 4, ref_floats.to_byte_array())
	_vat_parents_buffer = _vat_rd.storage_buffer_create(all_parents.size() * 4, all_parents.to_byte_array())
	_vat_inverse_bind_buffer = _vat_rd.storage_buffer_create(all_bind.size() * 4, all_bind.to_byte_array())
	_vat_clips_buffer = _vat_rd.storage_buffer_create(clips_bytes.size(), clips_bytes)
	var pose_bytes := PackedByteArray()
	pose_bytes.resize(_vat_pose_capacity * 16)
	var sample_rate := float(_vat_animation_meta.get("sample_rate", 30.0))
	for slot in _vat_model_count:
		for bucket in _vat_buckets:
			var pose_id := slot * _vat_buckets + bucket
			var offset := pose_id * 16
			var bucket_phase := float(bucket) / float(_vat_buckets)
			var sample_time := fposmod(bucket_phase * _vat_duration, _vat_duration)
			pose_bytes.encode_u32(offset + 0, _vat_clip_index)
			pose_bytes.encode_float(offset + 4, sample_time)
			pose_bytes.encode_float(offset + 8, sample_rate)
			pose_bytes.encode_u32(offset + 12, slot)
	_vat_poses_buffer = _vat_rd.storage_buffer_create(pose_bytes.size(), pose_bytes)
	for rid in [_vat_skeleton_info_buffer, _vat_skeleton_ref_buffer, _vat_parents_buffer,
		_vat_inverse_bind_buffer, _vat_clips_buffer, _vat_poses_buffer]:
		if not rid.is_valid():
			push_error("failed to create VAT RD buffer")
			return false
	var uniforms: Array[RDUniform] = []
	var anim_uniform := RDUniform.new()
	anim_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	anim_uniform.binding = 0
	anim_uniform.add_id(_vat_sampler)
	anim_uniform.add_id(_vat_anim_texture)
	uniforms.append(anim_uniform)
	_vat_append_buffer_uniform(uniforms, 1, _vat_skeleton_info_buffer)
	_vat_append_buffer_uniform(uniforms, 2, _vat_skeleton_ref_buffer)
	_vat_append_buffer_uniform(uniforms, 3, _vat_parents_buffer)
	_vat_append_buffer_uniform(uniforms, 4, _vat_inverse_bind_buffer)
	_vat_append_buffer_uniform(uniforms, 5, _vat_clips_buffer)
	_vat_append_buffer_uniform(uniforms, 6, _vat_poses_buffer)
	var palette_uniform := RDUniform.new()
	palette_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	palette_uniform.binding = 7
	palette_uniform.add_id(_vat_palette_texture)
	uniforms.append(palette_uniform)
	_vat_uniform_set = _vat_rd.uniform_set_create(uniforms, _vat_compute_shader, 0)
	return _vat_uniform_set.is_valid()


## Appends one storage-buffer binding to a compute uniform list.
func _vat_append_buffer_uniform(p_uniforms: Array[RDUniform], p_binding: int, p_buffer: RID) -> void:
	var uniform := RDUniform.new()
	uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	uniform.binding = p_binding
	uniform.add_id(p_buffer)
	p_uniforms.append(uniform)


## Builds MultiMesh instances (and their per-model materials) from the source
## scenes' skinned meshes and per-avatar grid transforms.
func _create_vat_multimeshes(p_scenes: Array[PackedScene], p_grid_half_x: float, p_grid_half_z: float) -> void:
	_vat_multimesh_count = 0
	var extent := maxf(_grid_max_dim, 10.0) * 0.75 + 4.0
	var aabb := AABB(Vector3(-extent, -3.0, -extent), Vector3(extent * 2.0, 8.0, extent * 2.0))
	if _terrain_enabled:
		var y_min := _terrain_min_height - 3.0
		var y_max := _terrain_max_height + 4.0
		aabb = AABB(Vector3(-extent, y_min, -extent), Vector3(extent * 2.0, y_max - y_min, extent * 2.0))
	for slot in _vat_model_count:
		if slot >= p_scenes.size() or p_scenes[slot] == null:
			continue
		var avatar_count := 0
		if slot < _count:
			avatar_count = (_count - 1 - slot) / _vat_model_count + 1
		if avatar_count <= 0:
			continue
		var scene_root := p_scenes[slot].instantiate() as Node3D
		if scene_root == null:
			continue
		var mesh_parts: Array = []
		_collect_vat_mesh_parts(scene_root, Transform3D.IDENTITY, mesh_parts)
		_vat_mesh_part_count += mesh_parts.size()
		for part_variant in mesh_parts:
			var part: Dictionary = part_variant
			var part_mesh := part.get("mesh") as Mesh
			var part_xform := part.get("transform") as Transform3D
			if part_mesh == null:
				continue
			var multimesh := MultiMesh.new()
			multimesh.transform_format = MultiMesh.TRANSFORM_3D
			multimesh.use_custom_data = true
			multimesh.mesh = part_mesh
			multimesh.instance_count = avatar_count
			for local_j in avatar_count:
				var idx := slot + local_j * _vat_model_count
				var col := idx % _grid_cols
				var row := idx / _grid_cols
				var ax := (float(col) - float(_grid_cols - 1) * 0.5) * GRID_SPACING
				var az := (float(row) - float(_grid_rows - 1) * 0.5) * GRID_SPACING
				var base_yaw := deg_to_rad(_avatar_yaw_deg + float(idx) * _avatar_yaw_step_deg)
				if absf(_avatar_spin_deg_s) > 0.0001:
					base_yaw = 0.0
				var ay := _terrain_height_at(ax, az) if _terrain_enabled else 0.0
				var avatar_xform := Transform3D(Basis(Vector3.UP, base_yaw), Vector3(ax, ay, az))
				multimesh.set_instance_transform(local_j, avatar_xform * part_xform)
				multimesh.set_instance_custom_data(local_j, Color(_vat_instance_phase_offset(idx), 0.0, 0.0, 0.0))
			var instance := MultiMeshInstance3D.new()
			instance.name = "VatMultiMesh_%d_%d" % [slot, _vat_multimesh_count]
			instance.multimesh = multimesh
			if bool(part.get("alpha", false)) and slot < _vat_alpha_materials.size():
				instance.material_override = _vat_alpha_materials[slot]
			else:
				instance.material_override = _vat_materials[slot]
			instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			instance.custom_aabb = aabb
			add_child(instance)
			_vat_multimeshes.append(instance)
			_vat_multimesh_count += 1
		scene_root.free()


## Recursively collects skinned mesh resources and accumulated transforms.
func _collect_vat_mesh_parts(p_node: Node, p_parent_xform: Transform3D, r_parts: Array) -> void:
	var local_xform := p_parent_xform
	if p_node is Node3D:
		local_xform = p_parent_xform * (p_node as Node3D).transform
	if p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null and mesh_instance.skin != null:
			r_parts.append({"mesh": mesh_instance.mesh, "transform": local_xform})
	for child in p_node.get_children():
		_collect_vat_mesh_parts(child, local_xform, r_parts)


## Returns the initial per-instance phase offset stored in MultiMesh custom data.
func _vat_instance_phase_offset(p_index: int) -> float:
	if not _animate:
		return 0.0
	return fposmod(float(p_index) * 0.137 / _vat_duration + _anim_phase, 1.0)


## Returns the per-avatar phase stored in SAT shadow quads.
func _vat_shadow_phase(p_index: int) -> float:
	if not _animate:
		return fposmod(_anim_phase, 1.0)
	return _vat_instance_phase_offset(p_index)


## Returns the shared timeline phase passed to all VAT materials.
func _vat_shader_timeline_phase() -> float:
	return _vat_phase if _animate else fposmod(_anim_phase, 1.0)


## Advances the shared VAT clock using wall-clock delta before each frame runs.
func _vat_advance_clock() -> void:
	var now := Time.get_ticks_usec()
	var dt := 0.0 if _vat_last_usec == 0 else float(now - _vat_last_usec) / 1000000.0
	_vat_last_usec = now
	if not _animate or _reported:
		return
	_vat_phase = fposmod(_vat_phase + dt * _anim_speed / maxf(_vat_duration, 0.001), 1.0)


## Updates shared timeline phase uniforms on every model material.
func _vat_update_shader_phase() -> void:
	var phase := _vat_shader_timeline_phase()
	for mat in _vat_materials:
		mat.set_shader_parameter("timeline_phase", phase)


## Dispatches one batched compute pass covering all palette rows.
func _vat_dispatch_palette() -> void:
	if not _vat_uniform_set.is_valid():
		return
	var t0 := Time.get_ticks_usec()
	var list := _vat_rd.compute_list_begin()
	_vat_rd.compute_list_bind_compute_pipeline(list, _vat_compute_pipeline)
	_vat_rd.compute_list_bind_uniform_set(list, _vat_uniform_set, 0)
	_vat_rd.compute_list_dispatch(list, _vat_pose_capacity, 1, 1)
	_vat_rd.compute_list_end()
	_vat_dispatch_usec = Time.get_ticks_usec() - t0
	_vat_dispatch_count += 1


## Advances the shared clock/dispatches VAT palette before base process work.
func _process(p_delta: float) -> void:
	if _vat_ready and not _vat_plain_mm:
		_vat_advance_clock()
		_vat_update_shader_phase()
		_vat_dispatch_palette()
	super._process(p_delta)


## Populates SAT avatar caches from the lightweight roots and shared phase model.
func _sat_compute_avatar_phases() -> void:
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
	var empty_geometry: Array = []
	for i in _avatars.size():
		_sat_avatar_rect[i] = Vector4(0.0, 0.0, 1.0, 1.0)
		var gt := _avatars[i].global_transform
		_sat_avatar_inv_basis[i] = gt.basis.inverse()
		_sat_avatar_ax[i] = gt.basis.x.normalized()
		_sat_avatar_az[i] = gt.basis.z.normalized()
		_sat_avatar_origin[i] = gt.origin
		_sat_avatar_geometry[i] = empty_geometry
		_sat_avatar_phase[i] = _vat_shadow_phase(i)
	_sat_ref_player = null
	_sat_ref_phase0 = _vat_shadow_phase(0)


## Updates SAT shadow phase uniforms from the shared VAT timeline clock.
func _sat_update(p_dt: float) -> void:
	if not _sat:
		return
	_sat_poll_stream_preload()
	_sat_poll_prewarm()
	if not _sat:
		return
	if _sat_freeze:
		return
	var offset := _vat_phase if _animate else 0.0
	_sat_current_phase_offset = offset
	if absf(offset - _sat_applied_phase_offset) > 0.0000001:
		_sat_applied_phase_offset = offset
		for ent in _sat_entries:
			if ent.is_empty():
				continue
			(ent["mat"] as ShaderMaterial).set_shader_parameter("sat_phase_offset", offset)
	_sat_maybe_rebuild()


## Adds ATM/VAT workload details to the base ready summary.
func _print_ready_summary(p_model_slots: int) -> void:
	super._print_ready_summary(p_model_slots)
	print("ANIM_BENCH_VAT_READY buckets=%d models=%d mesh_parts=%d multimeshes=%d pose_capacity=%d palette_width=%d palette_bytes=%d palette_kb=%.1f animation_texture_bytes=%d duration=%.6f clip=%s dispatch_per_frame=%d plain_mm=%d" % [
		_vat_buckets, _vat_model_count, _vat_mesh_part_count, _vat_multimesh_count,
		_vat_pose_capacity, _vat_palette_width, _vat_pose_capacity * _vat_palette_width * 16,
		float(_vat_pose_capacity * _vat_palette_width * 16) / 1024.0,
		int(_vat_animation_meta.get("width", 0)) * int(_vat_animation_meta.get("height", 0)) * 8,
		_vat_duration, _clip, 0 if _vat_plain_mm else 1, 1 if _vat_plain_mm else 0,
	])


## Prints a VAT-specific result line alongside the base benchmark result.
func _print_result_report(p_metrics: Dictionary, p_gpi: Dictionary, p_mem_deltas: Dictionary) -> void:
	super._print_result_report(p_metrics, p_gpi, p_mem_deltas)
	print("ANIM_BENCH_VAT_RESULT buckets=%d models=%d mesh_parts=%d multimeshes=%d pose_capacity=%d palette_width=%d palette_bytes=%d animation_texture_bytes=%d duration=%.6f clip=%s animate=%d dispatch_per_frame=%d last_dispatch_usec=%d dispatches=%d plain_mm=%d" % [
		_vat_buckets, _vat_model_count, _vat_mesh_part_count, _vat_multimesh_count,
		_vat_pose_capacity, _vat_palette_width, _vat_pose_capacity * _vat_palette_width * 16,
		int(_vat_animation_meta.get("width", 0)) * int(_vat_animation_meta.get("height", 0)) * 8,
		_vat_duration, _clip, 1 if _animate else 0, 0 if _vat_plain_mm else 1,
		_vat_dispatch_usec, _vat_dispatch_count, 1 if _vat_plain_mm else 0,
	])


## Reads a UTF-8 text file and strips an optional leading BOM.
func _read_vat_text_without_bom(p_path: String) -> String:
	var text := FileAccess.get_file_as_string(p_path)
	if text.length() > 0 and text.unicode_at(0) == 0xFEFF:
		text = text.substr(1)
	return text


## Releases VAT RD/scene resources after base shutdown handling.
func _exit_tree() -> void:
	super._exit_tree()
	for mat in _vat_materials:
		mat.set_shader_parameter("palette_tex", null)
	_vat_materials.clear()
	for node in _vat_multimeshes:
		if node != null and is_instance_valid(node):
			node.multimesh = null
			node.material_override = null
	_vat_multimeshes.clear()
	if _vat_palette_view != null:
		_vat_palette_view.texture_rd_rid = RID()
		_vat_palette_view = null
	if _vat_rd == null:
		return
	var rids: Array[RID] = [
		_vat_uniform_set, _vat_compute_pipeline, _vat_compute_shader, _vat_sampler,
		_vat_anim_texture, _vat_palette_texture, _vat_skeleton_info_buffer,
		_vat_skeleton_ref_buffer, _vat_parents_buffer, _vat_inverse_bind_buffer,
		_vat_clips_buffer, _vat_poses_buffer,
	]
	for rid in rids:
		if rid.is_valid():
			_vat_rd.free_rid(rid)
	_vat_uniform_set = RID()
	_vat_compute_pipeline = RID()
	_vat_compute_shader = RID()
	_vat_sampler = RID()
	_vat_anim_texture = RID()
	_vat_palette_texture = RID()
	_vat_skeleton_info_buffer = RID()
	_vat_skeleton_ref_buffer = RID()
	_vat_parents_buffer = RID()
	_vat_inverse_bind_buffer = RID()
	_vat_clips_buffer = RID()
	_vat_poses_buffer = RID()
