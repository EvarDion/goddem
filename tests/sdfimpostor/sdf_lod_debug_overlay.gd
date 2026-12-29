## Canvas overlay for SDF LOD debug visualisation.
## The benchmark owns the data and draw routines; this Control only requests redraws.
extends Control

var main = null
var overlay_script_ready := false


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	overlay_script_ready = true


func _process(_delta: float) -> void:
	if not visible or main == null:
		return
	if main.has_method("_draw_lod_debug_overlay"):
		queue_redraw()


func _draw() -> void:
	if main == null or not main.has_method("_draw_lod_debug_overlay"):
		return
	main._draw_lod_debug_overlay(self)
