extends Control
## A runnable WaveGraph example: plays the graph and builds a control for
## each of its inputs. Shared by every example scene.
##
## Command line: -- --selftest plays the example briefly and prints its voices.

@export var graph: WaveGraph
@export var title := ""
@export_multiline var description := ""
## Continuous sounds (engine, ambience) play until Stop; one-shots play per press.
@export var hold := false
## Extra button that plays this many times in one frame (UI double-click demo).
@export var burst := 0

var player: AudioStreamPlayer
var values := {}
var voices: Label


func _ready() -> void:
	set_anchors_preset(Control.PRESET_FULL_RECT)
	player = AudioStreamPlayer.new()
	player.stream = graph
	player.max_polyphony = 8
	add_child(player)
	graph.compile()
	_build_ui()
	if "--selftest" in OS.get_cmdline_user_args():
		_selftest()


func play() -> void:
	for input: Dictionary in graph.get_inputs():
		if input.type == "trigger":
			continue
		player.set("parameters/" + input.name, values.get(input.name, input.default))
	if hold and player.playing:
		return
	player.play()


## Fires a trigger input in the playing voice (starting one first if needed).
func fire(input_name: String) -> void:
	if not player.playing:
		play()
		await get_tree().process_frame
	graph.fire(input_name)


func stop() -> void:
	player.stop()


func _set_input(input_name: String, value: Variant) -> void:
	values[input_name] = value
	player.set("parameters/" + input_name, value) # playing voices follow continuous inputs


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo:
		if event.keycode in [KEY_SPACE, KEY_ENTER]:
			play()
		elif event.keycode == KEY_F:
			for input: Dictionary in graph.get_inputs():
				if input.type == "trigger":
					fire(input.name)
					break
		elif event.keycode == KEY_ESCAPE:
			stop()


func _process(_delta: float) -> void:
	var lines := PackedStringArray()
	var trace: Array = graph.get_voice_trace()
	for i in range(trace.size() - 1, maxi(-1, trace.size() - 7), -1):
		var v: Dictionary = trace[i]
		var clip := String(v.clip).get_file().get_basename()
		lines.append("#%d  %-8s  %-18s %+5.2f st   peak %s" % [v.id, v.state, clip, v.pitch_semitones,
			"silent" if v.peak < 1e-5 else "%.0f dB" % linear_to_db(v.peak)])
	voices.text = "\n".join(lines) if lines else "Press Play."


func _build_ui() -> void:
	var bg := ColorRect.new()
	bg.color = Color("1e1f22")
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(bg)
	var margin := MarginContainer.new()
	margin.set_anchors_preset(Control.PRESET_FULL_RECT)
	for side in ["left", "right", "top", "bottom"]:
		margin.add_theme_constant_override("margin_" + side, 28)
	add_child(margin)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 14)
	margin.add_child(box)

	var head := HBoxContainer.new()
	box.add_child(head)
	var back := Button.new()
	back.text = "← Examples"
	back.pressed.connect(func() -> void: get_tree().change_scene_to_file("res://examples/menu.tscn"))
	head.add_child(back)
	var t := Label.new()
	t.text = "  " + title
	t.add_theme_font_size_override("font_size", 24)
	head.add_child(t)

	var d := Label.new()
	d.text = description
	d.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	d.custom_minimum_size.x = 700
	d.modulate = Color(1, 1, 1, 0.8)
	box.add_child(d)

	var buttons := HBoxContainer.new()
	box.add_child(buttons)
	var p := Button.new()
	p.text = "▶ Play  [Space]" if not hold else "▶ Start  [Space]"
	p.pressed.connect(play)
	buttons.add_child(p)
	var s := Button.new()
	s.text = "■ Stop  [Esc]"
	s.pressed.connect(stop)
	buttons.add_child(s)
	if burst > 0:
		var b := Button.new()
		b.text = "Double-click ×%d" % burst
		b.tooltip_text = "Plays %d times in the same frame: the cooldown lets one through." % burst
		b.pressed.connect(func() -> void:
			for i in burst:
				player.play())
		buttons.add_child(b)

	for input: Dictionary in graph.get_inputs():
		var row := HBoxContainer.new()
		var l := Label.new()
		l.text = input.name
		l.custom_minimum_size.x = 120
		row.add_child(l)
		values[input.name] = input.default
		match input.type:
			"trigger":
				var f := Button.new()
				f.text = "Fire %s  [F]" % input.name
				f.pressed.connect(func() -> void: fire(input.name))
				row.add_child(f)
			"enum":
				var ob := OptionButton.new()
				for o in input.options:
					ob.add_item(o)
				ob.select(int(input.default))
				ob.item_selected.connect(func(i: int) -> void: _set_input(input.name, i))
				row.add_child(ob)
			"bool":
				var cb := CheckBox.new()
				cb.button_pressed = input.default != 0.0
				cb.toggled.connect(func(on: bool) -> void: _set_input(input.name, on))
				row.add_child(cb)
			_:
				var slider := HSlider.new()
				slider.min_value = input.min
				slider.max_value = input.max
				slider.step = 0.001
				slider.value = input.default
				slider.custom_minimum_size.x = 420
				var shown := Label.new()
				shown.text = "%.2f" % input.default
				slider.value_changed.connect(func(v: float) -> void:
					shown.text = "%.2f" % v
					_set_input(input.name, v))
				row.add_child(slider)
				row.add_child(shown)
		box.add_child(row)

	voices = Label.new()
	var mono := SystemFont.new()
	mono.font_names = PackedStringArray(["Consolas", "DejaVu Sans Mono", "Menlo", "monospace"])
	voices.add_theme_font_override("font", mono)
	voices.add_theme_font_size_override("font_size", 14)
	box.add_child(voices)


func _selftest() -> void:
	await get_tree().create_timer(0.2).timeout
	play()
	await get_tree().create_timer(1.0).timeout
	var v: Array = graph.get_voice_trace()
	print("SELFTEST %s voices: %s" % [title, v])
	var ok: bool = not v.is_empty() and v.back().peak > 0.01
	print("SELFTEST RESULT: ", "PASS" if ok else "FAIL")
	get_tree().quit(0 if ok else 1)
