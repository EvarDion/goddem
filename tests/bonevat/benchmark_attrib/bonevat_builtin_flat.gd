## Goddem Bone VAT attribution control: built-in animation with VAT-parity rendering.
##
## Uses the stock per-avatar AnimationPlayer / Skeleton3D / skinned
## MeshInstance3D scene tree (unchanged main.gd spawning and animation), but
## replaces skinned-mesh materials with the same flat unshaded per-model tint as
## the VAT arm and hides non-skinned attachment props. This isolates material /
## prop rendering work from animation architecture and MultiMesh batching. It
## is an opt-in experimental attribution control, not a production rendering
## mode. Run with --anim=1 or --anim=0 to measure active animation cost under
## parity rendering, and compare against res://main.tscn and the VAT arm.
extends "res://main.gd"

const FLAT_SHADER_PATH := "res://bonevat/bonevat_flat_parity.gdshader"
const MODEL_TINTS := [
	Color(0.72, 0.78, 0.86),
	Color(0.86, 0.66, 0.56),
	Color(0.56, 0.76, 0.58),
	Color(0.82, 0.76, 0.56),
]

var _flat_meshes := 0
var _flat_hidden_props := 0


## Spawns stock avatars, then applies flat parity materials and hides props.
func _spawn_avatars(p_scenes: Array[PackedScene], p_model_slots: int) -> void:
	super._spawn_avatars(p_scenes, p_model_slots)
	_apply_flat_parity(p_model_slots)


## Applies one shared flat unshaded per-model material to skinned meshes and
## hides non-skinned mesh props to match the VAT arm's mesh-part set.
func _apply_flat_parity(p_model_slots: int) -> void:
	var flat_shader := load(FLAT_SHADER_PATH) as Shader
	if flat_shader == null:
		push_error("missing flat parity shader: %s" % FLAT_SHADER_PATH)
		return
	var slot_count := maxi(1, p_model_slots)
	var materials: Array[ShaderMaterial] = []
	for slot in slot_count:
		var material := ShaderMaterial.new()
		material.shader = flat_shader
		material.set_shader_parameter("albedo", MODEL_TINTS[slot % MODEL_TINTS.size()])
		materials.append(material)
	for i in _avatars.size():
		_apply_flat_avatar(_avatars[i], materials[i % materials.size()])
	print("ANIM_BENCH_BUILTIN_FLAT flat_meshes=%d hidden_props=%d models=%d" % [
		_flat_meshes, _flat_hidden_props, slot_count,
	])


## Recursively assigns the flat material to skinned meshes and hides others.
func _apply_flat_avatar(p_node: Node, p_material: ShaderMaterial) -> void:
	if p_node is MeshInstance3D:
		var mesh_instance := p_node as MeshInstance3D
		if mesh_instance.mesh != null and mesh_instance.skin != null:
			mesh_instance.material_override = p_material
			_flat_meshes += 1
		else:
			mesh_instance.visible = false
			_flat_hidden_props += 1
	for child in p_node.get_children():
		_apply_flat_avatar(child, p_material)
