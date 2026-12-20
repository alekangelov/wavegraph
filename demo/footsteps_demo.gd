extends Node3D
## WaveGraph footsteps demo: the first playable example.
##
## A Footsteps AudioStreamPlayer3D plays footsteps.wavegraph (a WaveGraph) with
## Max Polyphony 4. Surfaces: 0 = gravel, 1 = concrete. Speed (0-1) sets the
## step's loudness and follows changes even while a step is ringing.
##
## Keys: 1 gravel step, 2 concrete step, Space two-surface test, W auto-walk.
## Command line: -- --selftest runs the two-surface test, prints the voice
## trace and quits (exit code 0 when it behaves as specified).
## -- --run-test=step3_overlap runs one of the test scenes in an exported build
## (exported templates don't accept a scene path on the command line).

@onready var steps: AudioStreamPlayer3D = $Footsteps

var graph: WaveGraph
var speed := 0.5
var walking := false
var walk_timer := 0.0
var walk_surface := 0
var trace_label: Label
var stats_label: Label
var speed_label: Label


func play_step(surface_id: int, step_speed: float) -> void:
	steps.set("parameters/surface", surface_id)
	steps.set("parameters/speed", clampf(step_speed, 0.0, 1.0))
	steps.play()


func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--run-test="):
			get_tree().change_scene_to_file.call_deferred("res://tests/%s.tscn" % arg.get_slice("=", 1))
			return
	graph = steps.stream
	graph.compile() # decode clips now, not on the first step
	_build_ui()
	if "--selftest" in OS.get_cmdline_user_args():
		_selftest()


func two_surface_test() -> void:
	# Gravel at speed 0.2, then concrete 120 ms later at speed 0.8.
	play_step(0, 0.2)
	await get_tree().create_timer(0.12).timeout
	play_step(1, 0.8)


func _process(delta: float) -> void:
	if walking:
		walk_timer -= delta
		if walk_timer <= 0.0:
			play_step(walk_surface, speed)
			walk_timer = lerpf(0.65, 0.3, speed)
	_update_trace()


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo:
		match event.keycode:
			KEY_1: play_step(0, speed)
			KEY_2: play_step(1, speed)
			KEY_SPACE: two_surface_test()
			KEY_W: _set_walking(not walking)


func _set_walking(on: bool) -> void:
	walking = on
	walk_timer = 0.0


func _update_trace() -> void:
	var lines := PackedStringArray(["voice  state    surface   clip          pitch   speed start→now   peak"])
	var trace: Array = graph.get_voice_trace()
	for i in range(maxi(0, trace.size() - 10), trace.size()):
		var v: Dictionary = trace[i]
		lines.append("%5d  %-8s %-9s %-13s %+5.2f   %4.2f → %4.2f       %4.2f" % [
			v.id, v.state, ["gravel", "concrete"][int(v.inputs_start.surface)], String(v.clip).get_file().get_basename(),
			v.pitch_semitones, v.inputs_start.speed, v.inputs_now.speed, v.peak])
	trace_label.text = "\n".join(lines)
	var s := WaveGraph.get_mix_stats()
	stats_label.text = "callbacks %d   mix time %.3f s   worst callback %.0f µs   output %d Hz" % [s.calls, s.seconds_total, s.max_call_us, AudioServer.get_mix_rate()]


func _build_ui() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	var panel := PanelContainer.new()
	panel.position = Vector2(24, 24)
	layer.add_child(panel)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 10)
	panel.add_child(box)

	var back := Button.new()
	back.text = "← Examples"
	back.pressed.connect(func() -> void: get_tree().change_scene_to_file("res://examples/menu.tscn"))
	box.add_child(back)
	var title := Label.new()
	title.text = "WaveGraph · footsteps demo"
	title.add_theme_font_size_override("font_size", 22)
	box.add_child(title)

	var row := HBoxContainer.new()
	box.add_child(row)
	_button(row, "Gravel step  [1]", func() -> void: play_step(0, speed))
	_button(row, "Concrete step  [2]", func() -> void: play_step(1, speed))
	_button(row, "Two-surface test  [Space]", two_surface_test)
	var walk := CheckButton.new()
	walk.text = "Auto-walk  [W]"
	walk.toggled.connect(_set_walking)
	row.add_child(walk)
	var surface := OptionButton.new()
	surface.add_item("Walk on gravel")
	surface.add_item("Walk on concrete")
	surface.item_selected.connect(func(i: int) -> void: walk_surface = i)
	row.add_child(surface)

	var speed_row := HBoxContainer.new()
	box.add_child(speed_row)
	speed_label = Label.new()
	speed_label.custom_minimum_size.x = 120
	speed_row.add_child(speed_label)
	var slider := HSlider.new()
	slider.min_value = 0.0
	slider.max_value = 1.0
	slider.step = 0.01
	slider.value = speed
	slider.custom_minimum_size.x = 360
	slider.value_changed.connect(func(v: float) -> void:
		speed = v
		speed_label.text = "Speed %.2f" % v
		steps.set("parameters/speed", v)) # playing steps follow too
	speed_row.add_child(slider)
	speed_label.text = "Speed %.2f" % speed

	trace_label = Label.new()
	var mono := SystemFont.new()
	mono.font_names = PackedStringArray(["Consolas", "DejaVu Sans Mono", "Menlo", "monospace"])
	trace_label.add_theme_font_override("font", mono)
	trace_label.add_theme_font_size_override("font_size", 14)
	box.add_child(trace_label)
	stats_label = Label.new()
	stats_label.modulate = Color(1, 1, 1, 0.6)
	box.add_child(stats_label)


func _button(parent: Node, text: String, action: Callable) -> void:
	var b := Button.new()
	b.text = text
	b.pressed.connect(action)
	parent.add_child(b)


func _selftest() -> void:
	await get_tree().create_timer(0.3).timeout
	await two_surface_test()
	await get_tree().create_timer(0.1).timeout
	var trace: Array = graph.get_voice_trace()
	for v: Dictionary in trace:
		print("SELFTEST voice ", v)
	var ok := trace.size() == 2
	if ok:
		var a: Dictionary = trace[0]
		var b: Dictionary = trace[1]
		ok = a.state == "playing" and b.state == "playing" \
			and int(a.inputs_start.surface) == 0 and int(b.inputs_start.surface) == 1 \
			and String(a.clip).contains("gravel") and String(b.clip).contains("concrete") \
			and is_equal_approx(a.inputs_start.speed, 0.2) and is_equal_approx(a.inputs_now.speed, 0.8) \
			and is_equal_approx(b.inputs_now.speed, 0.8) and a.peak > 0.0 and b.peak > 0.0
	await get_tree().create_timer(1.0).timeout
	var s := WaveGraph.get_mix_stats()
	print("SELFTEST mix stats ", s)
	print("SELFTEST RESULT: ", "PASS" if ok else "FAIL")
	get_tree().quit(0 if ok else 1)
