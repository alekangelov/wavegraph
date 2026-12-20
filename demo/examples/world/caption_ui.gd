class_name WaveGraphCaptionUI
extends CanvasLayer
## A minimal caption display for WaveGraphCaptions: subtitles at the bottom
## of the screen, each with an arrow showing where the sound is, faded by
## loudness, plus a ring indicator around the screen centre. Drop it in any
## scene; captions from Caption nodes appear by themselves. Copy and restyle
## it for your game.

## Captions shown at once; extra ones push out the oldest (lowest priority first).
@export var max_lines := 3
@export var font_size := 26
## Show the ring of direction markers around the screen centre.
@export var show_ring := true

var _lines: Array[Dictionary] = [] # {text, direction, loudness, until, spatial, priority}
var _box: VBoxContainer
var _ring: Control


func _ready() -> void:
	layer = 100
	var root := Control.new()
	root.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(root)
	_ring = Control.new()
	_ring.set_anchors_preset(Control.PRESET_FULL_RECT)
	_ring.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_ring.draw.connect(_draw_ring)
	root.add_child(_ring)
	_box = VBoxContainer.new()
	_box.set_anchors_preset(Control.PRESET_CENTER_BOTTOM)
	_box.grow_horizontal = Control.GROW_DIRECTION_BOTH
	_box.grow_vertical = Control.GROW_DIRECTION_BEGIN
	_box.position.y -= 40
	_box.alignment = BoxContainer.ALIGNMENT_END
	_box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	root.add_child(_box)
	if Engine.has_singleton("WaveGraphCaptions"):
		Engine.get_singleton("WaveGraphCaptions").caption_detailed.connect(_on_caption)


func _on_caption(info: Dictionary) -> void:
	var now := Time.get_ticks_msec() / 1000.0
	# The same caption again just refreshes it.
	for l in _lines:
		if l.text == info.text:
			l.until = now + maxf(info.duration, 1.0)
			l.direction = info.direction_deg
			l.loudness = info.loudness
			_refresh()
			return
	_lines.append({"text": info.text, "direction": info.direction_deg, "loudness": info.loudness,
		"until": now + maxf(info.duration, 1.0), "spatial": info.spatial, "priority": info.priority})
	while _lines.size() > max_lines:
		var drop := 0
		for i in _lines.size():
			if _lines[i].priority < _lines[drop].priority:
				drop = i
		_lines.remove_at(drop)
	_refresh()


func _process(_delta: float) -> void:
	var now := Time.get_ticks_msec() / 1000.0
	var before := _lines.size()
	_lines = _lines.filter(func(l: Dictionary) -> bool: return l.until > now)
	if _lines.size() != before:
		_refresh()
	if show_ring:
		_ring.queue_redraw()


## An arrow for a direction: azimuth 0 ahead, + right, ±180 behind.
static func arrow(direction: float) -> String:
	var a := wrapf(direction, -180.0, 180.0)
	var arrows := ["↑", "↗", "→", "↘", "↓", "↙", "←", "↖"]
	return arrows[int(round(wrapf(a, 0.0, 360.0) / 45.0)) % 8]


func _refresh() -> void:
	for c in _box.get_children():
		c.queue_free()
	for l in _lines:
		var panel := PanelContainer.new()
		var style := StyleBoxFlat.new()
		style.bg_color = Color(0, 0, 0, 0.7)
		style.set_corner_radius_all(6)
		style.content_margin_left = 14
		style.content_margin_right = 14
		style.content_margin_top = 4
		style.content_margin_bottom = 4
		panel.add_theme_stylebox_override("panel", style)
		panel.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
		var label := Label.new()
		label.text = ("%s  %s" % [arrow(l.direction), l.text]) if l.spatial else "[%s]" % l.text
		label.add_theme_font_size_override("font_size", font_size)
		# Quiet sounds are dimmer, but always readable.
		label.modulate.a = lerpf(0.6, 1.0, clampf(l.loudness, 0.0, 1.0))
		panel.add_child(label)
		_box.add_child(panel)


func _draw_ring() -> void:
	if not show_ring:
		return
	var center := _ring.size * 0.5
	var radius := minf(_ring.size.x, _ring.size.y) * 0.35
	for l in _lines:
		if not l.spatial:
			continue
		var a := deg_to_rad(l.direction)
		var dir := Vector2(sin(a), -cos(a))
		var tip := center + dir * radius
		var side := dir.orthogonal() * 10.0
		var col := Color(1, 0.85, 0.3, lerpf(0.4, 1.0, clampf(l.loudness, 0.0, 1.0)))
		_ring.draw_colored_polygon(PackedVector2Array([tip + dir * 18.0, tip + side, tip - side]), col)
