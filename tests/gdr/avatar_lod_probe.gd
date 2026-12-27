## Read-only avatar mesh-LOD probe for the benchmark avatar assets.
## Prints generated LOD counts, edge-length keys, triangle counts and skinning state.
extends SceneTree

# Read-only avatar mesh-LOD probe. Loads the benchmark avatar assets, walks
# every MeshInstance3D node and prints generated LOD count, edge-length keys,
# triangle counts and whether the mesh node is skinned.
#
# Run:
#   godot --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus \
#     --rendering-driver vulkan --resolution 640x360 --script W:\Work\Godot\goddem\tests\gdr\avatar_lod_probe.gd


const MODEL_PATHS := [
	"res://assets/avatars/elf-hunter.glb",
	"res://assets/avatars/dwarf-knight.glb",
	"res://assets/avatars/dwarf-berserker.glb",
	"res://assets/avatars/human-priest.glb",
]

var _frames := 0
var _done := false


## Loads the probe description.
func _initialize() -> void:
	print("LOD_PROBE_BEGIN")


## Recursively prints mesh-LOD information for MeshInstance3D nodes.
## @param p_node Node to inspect.
## @param p_model Display name of the source model.
func _walk(node: Node, model: String) -> void:
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		var mesh := mi.mesh
		if mesh != null:
			var skinned := mi.skin != null or str(mi.skeleton) != ""
			var mesh_rid := RID()
			if mesh.has_method("get_rid"):
				mesh_rid = mesh.get_rid()
			for s in mesh.get_surface_count():
				var arrays: Array = mesh.surface_get_arrays(s)
				var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX] if arrays.size() > Mesh.ARRAY_INDEX and arrays[Mesh.ARRAY_INDEX] != null else PackedInt32Array()
				var base_tris := indices.size() / 3 if indices.size() > 0 else 0
				var lods: Dictionary = RenderingServer.mesh_surface_get_lods(mesh_rid, s)
				var keys: Array = lods.keys()
				keys.sort()
				var parts: Array[String] = []
				for k in keys:
					var tris := int((lods[k] as PackedInt32Array).size() / 3)
					parts.append("%.5f:%d" % [float(k), tris])
				print("LOD_PROBE_PART model=%s node=%s skinned=%s surface=%d base_tris=%d lod_count=%d lods=[%s]" % [
					model, mi.name, str(skinned), s, base_tris, keys.size(), ",".join(parts)
				])
	for child in node.get_children():
		_walk(child, model)


## Finishes the probe after the first frame.
## @param _delta Unused frame delta.
## @return true to quit the SceneTree.
func _process(_delta: float) -> bool:
	_frames += 1
	if _done:
		return true
	_done = true
	for path in MODEL_PATHS:
		var scene := load(path) as PackedScene
		if scene == null:
			print("LOD_PROBE_LOAD_FAIL path=%s" % path)
			continue
		var instance := scene.instantiate()
		_walk(instance, path.get_file())
		instance.free()
	print("LOD_PROBE_END")
	quit()
	return true
