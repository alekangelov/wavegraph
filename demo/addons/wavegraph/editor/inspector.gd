# SPDX-License-Identifier: Apache-2.0
@tool
extends EditorInspectorPlugin
## The inspector of a WaveGraph or WaveGraphMusic: "Open in WaveGraph Studio"
## and a read-only summary (inputs or parameters, diagnostics). Editing
## happens in Studio.

signal open_requested(path: String)


func _can_handle(object: Object) -> bool:
	return object is WaveGraph or object is WaveGraphMusic


func _parse_begin(object: Object) -> void:
	var res := object as Resource
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 6)

	var button := Button.new()
	button.text = "Open in WaveGraph Studio"
	button.tooltip_text = "Edit this file in WaveGraph Studio (it opens this project and edits the file in place)."
	button.disabled = res.resource_path == "" or res.resource_path.contains("::")
	if button.disabled:
		button.tooltip_text = "Save the resource to its own file to edit it in Studio."
	button.pressed.connect(func() -> void: open_requested.emit(res.resource_path))
	box.add_child(button)

	var info := WGStudio.summary(res)
	var grid := GridContainer.new()
	grid.columns = 2
	for row: Array in info.rows:
		var key := Label.new()
		key.text = str(row[0])
		key.add_theme_color_override("font_color", Color(1, 1, 1, 0.6))
		grid.add_child(key)
		var value := Label.new()
		value.text = str(row[1])
		value.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		value.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		grid.add_child(value)
	box.add_child(grid)

	var diags: Array = info.diagnostics
	var status := Label.new()
	status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	if diags.is_empty():
		status.text = "Compiles: no problems."
	else:
		var lines := PackedStringArray()
		for d: Dictionary in diags:
			lines.append("%s: %s" % [str(d.get("severity", "")).capitalize(), str(d.get("message", ""))])
		status.text = "\n".join(lines)
		var errors := diags.any(func(d: Dictionary) -> bool: return str(d.get("severity", "")) == "error")
		status.add_theme_color_override("font_color", Color(1.0, 0.45, 0.4) if errors else Color(1.0, 0.8, 0.4))
	box.add_child(status)
	add_custom_control(box)
